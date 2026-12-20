"""Automate Ukrainian translation of Iblis Engine strings via the DeepL API."""
import argparse
import html
import json
import os
import re
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

# Matches the exact validation rules in tools/ukrainian.html.
VALIDATOR_TOKEN_RE = re.compile(r'%[-+#0-9.]*[a-zA-Z%]|ÿc.|\n|^\d+(?=\n)')
INLINE_TOKEN_RE = re.compile(r'%[-+#0-9.]*[a-zA-Z%]|ÿc.')
DIALOGUE_RE = re.compile(r'^(\d+\n)(.*)$', re.S)
TAG_RE = re.compile(r'<x\s+id="(\d+)"\s*/>')
BAD_CHARS_RE = re.compile(r'[\x00’ʼ]')
APOSTROPHES_RE = re.compile(r'[\u2018\u2019\u02bc\u2032]')

MAX_BATCH_ITEMS = 50
MAX_BATCH_BYTES = 96 * 1024  # DeepL limit is 128 KiB per request.


def load_entries(html_path: Path) -> list[list[str]]:
    text = html_path.read_text(encoding='utf-8')
    match = re.search(r'const entries = (\[.*?\]);', text, re.S)
    if not match:
        raise ValueError(f'Could not find embedded entries array in {html_path}')
    return json.loads(match.group(1))


def validator_tokens(text: str) -> list[str]:
    return VALIDATOR_TOKEN_RE.findall(text)


def validate_translation(original: str, translated: str) -> str:
    if not translated.strip():
        return 'Empty translation'
    if validator_tokens(translated) != validator_tokens(original):
        return 'Format codes, line breaks, or dialogue number do not match English'
    if BAD_CHARS_RE.search(translated):
        return "Contains null characters or non-straight apostrophe (')"
    return ''


def has_translatable_letters(text: str) -> bool:
    stripped = INLINE_TOKEN_RE.sub('', text)
    return bool(re.search(r'[A-Za-z]', stripped))


def normalize_output(text: str) -> str:
    text = text.replace('\x00', '')
    return APOSTROPHES_RE.sub("'", text)


def mask_tokens(text: str) -> tuple[str, list[str]]:
    """Escape XML special chars and wrap printf/color tokens in <x id="N"/>."""
    tokens: list[str] = []
    out: list[str] = []
    pos = 0
    for m in INLINE_TOKEN_RE.finditer(text):
        out.append(html.escape(text[pos:m.start()], quote=False))
        idx = len(tokens)
        tokens.append(m.group(0))
        out.append(f'<x id="{idx}"/>')
        pos = m.end()
    out.append(html.escape(text[pos:], quote=False))
    return ''.join(out), tokens


def unmask_tokens(text: str, tokens: list[str]) -> str:
    def repl(m: re.Match[str]) -> str:
        idx = int(m.group(1))
        return tokens[idx] if 0 <= idx < len(tokens) else m.group(0)

    restored = TAG_RE.sub(repl, text)
    return html.unescape(restored)


def split_dialogue_paragraphs(body: str) -> list[tuple[str, int]]:
    """Split a dialogue body into ('sep', 0) and ('para', line_count) pieces."""
    lines = body.split('\n')
    pieces: list[tuple[str, str, int]] = []  # (kind, text, line_count)
    buf: list[str] = []

    def flush_para() -> None:
        if not buf:
            return
        joined = ' '.join(part.strip() for part in buf if part.strip())
        pieces.append(('para', joined, len(buf)))
        buf.clear()

    for i, line in enumerate(lines):
        if line.strip():
            buf.append(line)
        else:
            flush_para()
            pieces.append(('blank', line, 1))
    flush_para()
    return pieces  # type: ignore[return-value]


def rewrap_to_lines(text: str, line_count: int) -> str:
    """Wrap text into exactly `line_count` lines on word boundaries when possible."""
    if line_count <= 1:
        return text
    words = text.split()
    if not words:
        return '\n' * (line_count - 1)
    if len(words) < line_count:
        # Rare edge case: fewer words than target lines; pad remaining lines with empty lines.
        return '\n'.join(words + [''] * (line_count - len(words)))

    total_len = sum(len(w) for w in words) + len(words) - 1
    target = total_len / line_count
    lines: list[str] = []
    cur: list[str] = []
    cur_len = 0
    remaining_lines = line_count

    for i, word in enumerate(words):
        remaining_words = len(words) - i
        if cur and remaining_lines > 1:
            # Must break if remaining words == remaining lines - 1,
            # or if adding this word overshoots target more than breaking now.
            add_len = cur_len + 1 + len(word)
            if remaining_words == remaining_lines - 1 or (
                abs(add_len - target) > abs(cur_len - target) and cur_len > 0
            ):
                lines.append(' '.join(cur))
                cur = [word]
                cur_len = len(word)
                remaining_lines -= 1
                continue
        cur.append(word)
        cur_len = len(word) if len(cur) == 1 else cur_len + 1 + len(word)

    lines.append(' '.join(cur))
    # Safety adjustment to guarantee exact line count.
    while len(lines) < line_count:
        lines.append('')
    if len(lines) > line_count:
        lines = lines[:line_count - 1] + [' '.join(lines[line_count - 1:])]
    return '\n'.join(lines)


def extract_segments(original: str) -> list[str]:
    """Return all unique translatable segments needed to reconstruct `original`."""
    m = DIALOGUE_RE.match(original)
    if m:
        _, body = m.groups()
        segs = []
        for kind, text, _ in split_dialogue_paragraphs(body):
            if kind == 'para' and has_translatable_letters(text):
                segs.append(text)
        return segs

    segs = []
    for line in original.split('\n'):
        core = line.strip()
        if core and has_translatable_letters(core):
            segs.append(core)
    return segs


def reconstruct(original: str, cache: dict[str, str]) -> str | None:
    """Reconstruct translated entry from `cache`. Returns None if any segment is missing."""
    m = DIALOGUE_RE.match(original)
    if m:
        header, body = m.groups()
        out_lines: list[str] = []
        for kind, text, line_count in split_dialogue_paragraphs(body):
            if kind == 'blank':
                out_lines.append(text)
            elif has_translatable_letters(text):
                if text not in cache:
                    return None
                translated_para = normalize_output(cache[text])
                out_lines.append(rewrap_to_lines(translated_para, line_count))
            else:
                out_lines.append(text)
        return header + '\n'.join(out_lines)

    out_lines = []
    for line in original.split('\n'):
        core = line.strip()
        if core and has_translatable_letters(core):
            if core not in cache:
                return None
            lead = line[:len(line) - len(line.lstrip())]
            trail = line[len(line.rstrip()):]
            out_lines.append(lead + normalize_output(cache[core]) + trail)
        else:
            out_lines.append(line)
    return '\n'.join(out_lines)


def api_base_url(api_key: str, override: str | None) -> str:
    if override:
        return override.rstrip('/')
    if api_key.endswith(':fx'):
        return 'https://api-free.deepl.com/v2'
    return 'https://api.deepl.com/v2'


def deepl_request(url: str, api_key: str, payload: dict | None = None) -> dict:
    headers = {
        'Authorization': f'DeepL-Auth-Key {api_key}',
        'User-Agent': 'Iblis-Engine-Translator/1.0',
    }
    data = None
    if payload is not None:
        headers['Content-Type'] = 'application/json'
        data = json.dumps(payload, ensure_ascii=False).encode('utf-8')
    req = urllib.request.Request(url, data=data, headers=headers)
    with urllib.request.urlopen(req, timeout=60) as resp:
        return json.loads(resp.read().decode('utf-8'))


def translate_batch(
    segments: list[str],
    api_key: str,
    base_url: str,
    source_lang: str,
    target_lang: str,
    max_retries: int = 5,
) -> list[str]:
    masked = [mask_tokens(s) for s in segments]
    payload = {
        'text': [m[0] for m in masked],
        'source_lang': source_lang,
        'target_lang': target_lang,
        'tag_handling': 'xml',
        'ignore_tags': ['x'],
        'preserve_formatting': True,
    }
    url = f'{base_url}/translate'
    delay = 2.0
    for attempt in range(max_retries):
        try:
            resp = deepl_request(url, api_key, payload)
            translations = resp['translations']
            if len(translations) != len(segments):
                raise RuntimeError(
                    f'Expected {len(segments)} translations, got {len(translations)}'
                )
            return [
                unmask_tokens(t['text'], tokens)
                for t, (_, tokens) in zip(translations, masked, strict=True)
            ]
        except urllib.error.HTTPError as exc:
            body = exc.read().decode('utf-8', errors='replace')
            if exc.code == 456:
                raise RuntimeError('DeepL quota exceeded (HTTP 456). Progress saved to cache.') from exc
            if exc.code in (429, 500, 502, 503, 504) and attempt + 1 < max_retries:
                print(f'HTTP {exc.code} from DeepL; retrying in {delay:.0f}s...', file=sys.stderr)
                time.sleep(delay)
                delay = min(delay * 2, 60.0)
                continue
            raise RuntimeError(f'DeepL HTTP {exc.code}: {body}') from exc
        except urllib.error.URLError as exc:
            if attempt + 1 < max_retries:
                print(f'Network error ({exc}); retrying in {delay:.0f}s...', file=sys.stderr)
                time.sleep(delay)
                delay = min(delay * 2, 60.0)
                continue
            raise
    raise RuntimeError('Exceeded maximum retries')


def make_batches(segments: list[str]) -> list[list[str]]:
    batches: list[list[str]] = []
    cur: list[str] = []
    cur_bytes = 0
    for seg in segments:
        masked, _ = mask_tokens(seg)
        size = len(masked.encode('utf-8')) + 8
        if cur and (len(cur) >= MAX_BATCH_ITEMS or cur_bytes + size > MAX_BATCH_BYTES):
            batches.append(cur)
            cur = []
            cur_bytes = 0
        cur.append(seg)
        cur_bytes += size
    if cur:
        batches.append(cur)
    return batches


def save_json_atomic(path: Path, data: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + '.tmp')
    tmp.write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    tmp.replace(path)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        '--input', type=Path, default=Path('build/Ukrainian.html'),
        help='Path to generated Ukrainian.html (default: build/Ukrainian.html)',
    )
    parser.add_argument(
        '--output', type=Path, default=Path('build/uk.json'),
        help='Output uk.json path (default: build/uk.json)',
    )
    parser.add_argument(
        '--cache', type=Path, default=Path('build/deepl_cache.json'),
        help='Persistent translation cache for resuming (default: build/deepl_cache.json)',
    )
    parser.add_argument(
        '--api-key', default=os.environ.get('DEEPL_API_KEY', ''),
        help='DeepL API key (defaults to DEEPL_API_KEY env var)',
    )
    parser.add_argument('--api-url', default=None, help='Override DeepL API base URL')
    parser.add_argument('--source-lang', default='EN', help='Source language (default: EN)')
    parser.add_argument('--target-lang', default='UK', help='Target language (default: UK)')
    parser.add_argument(
        '--source', action='append', default=[],
        help='Filter by source table (e.g. --source Iblis --source patchstring.tbl)',
    )
    parser.add_argument(
        '--limit', type=int, default=0,
        help='Translate at most N uncached segments this run (0 = all)',
    )
    parser.add_argument(
        '--include-invalid', action='store_true',
        help='Include entries that fail token validation in output (for review in Ukrainian.html)',
    )
    parser.add_argument('--dry-run', action='store_true', help='Print character counts without calling DeepL')
    parser.add_argument('--check-usage', action='store_true', help='Print DeepL account character usage and exit')
    args = parser.parse_args()

    if args.check_usage:
        if not args.api_key:
            print('Error: set DEEPL_API_KEY or pass --api-key', file=sys.stderr)
            return 1
        base_url = api_base_url(args.api_key, args.api_url)
        usage = deepl_request(f'{base_url}/usage', args.api_key)
        used = usage.get('character_count', 0)
        limit = usage.get('character_limit', 0)
        pct = (used / limit * 100) if limit else 0.0
        print(f'DeepL usage: {used:,} / {limit:,} chars ({pct:.1f}%) — {limit - used:,} remaining')
        return 0

    entries = load_entries(args.input)
    if args.source:
        allowed = set(args.source)
        selected = [e for e in entries if e[3] in allowed]
    else:
        selected = entries

    cache: dict[str, str] = {}
    if args.cache.exists():
        cache = json.loads(args.cache.read_text(encoding='utf-8'))

    # Collect unique segments in deterministic order.
    seen: set[str] = set()
    all_segments: list[str] = []
    for _, _, text, _ in selected:
        for seg in extract_segments(text):
            if seg not in seen:
                seen.add(seg)
                all_segments.append(seg)

    pending = [s for s in all_segments if s not in cache]
    if args.limit > 0:
        pending = pending[:args.limit]

    pending_chars = sum(len(s) for s in pending)
    total_chars = sum(len(s) for s in all_segments)
    batches = make_batches(pending)

    print(
        f'Selected entries: {len(selected):,} / {len(entries):,}\n'
        f'Unique segments : {len(all_segments):,} ({total_chars:,} chars)\n'
        f'Already cached  : {len(all_segments) - len(pending):,}\n'
        f'To translate now: {len(pending):,} segments ({pending_chars:,} chars) in {len(batches)} batches'
    )

    if args.dry_run:
        return 0

    if pending:
        if not args.api_key:
            print('Error: set DEEPL_API_KEY or pass --api-key', file=sys.stderr)
            return 1
        base_url = api_base_url(args.api_key, args.api_url)
        done_segs = 0
        done_chars = 0
        try:
            for i, batch in enumerate(batches, 1):
                translated = translate_batch(
                    batch, args.api_key, base_url, args.source_lang, args.target_lang
                )
                for src, dst in zip(batch, translated, strict=True):
                    cache[src] = dst
                save_json_atomic(args.cache, cache)
                done_segs += len(batch)
                done_chars += sum(len(s) for s in batch)
                print(
                    f'[{i}/{len(batches)}] {done_segs:,}/{len(pending):,} segments '
                    f'({done_chars:,}/{pending_chars:,} chars)',
                    flush=True,
                )
        except KeyboardInterrupt:
            save_json_atomic(args.cache, cache)
            print('\nInterrupted — cache saved. Re-run to resume.', file=sys.stderr)
            return 130
        except RuntimeError as exc:
            save_json_atomic(args.cache, cache)
            print(f'\nStopped: {exc}', file=sys.stderr)
            return 1

    # Assemble uk.json from all entries that are fully translated in cache.
    output: dict[str, str] = {}
    needs_review: dict[str, dict[str, str]] = {}
    skipped_untranslatable = 0
    incomplete = 0

    for entry_id, key, original, group in entries:
        if not has_translatable_letters(original):
            skipped_untranslatable += 1
            continue
        translated = reconstruct(original, cache)
        if translated is None:
            incomplete += 1
            continue
        err = validate_translation(original, translated)
        if err:
            needs_review[entry_id] = {
                'source': group,
                'key': key,
                'error': err,
                'original': original,
                'translated': translated,
            }
            if args.include_invalid:
                output[entry_id] = translated
        else:
            output[entry_id] = translated

    save_json_atomic(args.output, output)
    print(
        f'\nWrote {len(output):,} translations to {args.output}\n'
        f'  Skipped (no letters): {skipped_untranslatable:,}\n'
        f'  Not yet cached      : {incomplete:,}\n'
        f'  Needs review        : {len(needs_review):,}'
    )
    if needs_review:
        review_path = args.output.with_suffix('.needs_review.json')
        save_json_atomic(review_path, needs_review)
        print(f'  Review report saved : {review_path}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())

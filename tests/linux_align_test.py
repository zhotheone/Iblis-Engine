"""An array's element must not keep the 16-byte alignment its array loses (tools/linux_align.py). Run: python3 tests/linux_align_test.py"""
import os, subprocess, sys, tempfile

IR = '''%struct.E = type { i32, i32, i32, i32 }
@a = internal global [64 x %struct.E] zeroinitializer, align 16
define void @f(i64 %0) {
  %2 = getelementptr inbounds [64 x %struct.E], ptr @a, i64 0, i64 %0
  %3 = getelementptr inbounds %struct.E, ptr %2, i32 0, i32 1
  %20 = alloca <4 x i32>, align 16
  call void @llvm.memcpy.p0.p0.i64(ptr align 16 %2, ptr align 16 %20, i64 16, i1 false)
  store i32 1, ptr %3, align 16
  ret void
}
'''
with tempfile.TemporaryDirectory() as d:
    a, b = os.path.join(d, 'a.ll'), os.path.join(d, 'b.ll')
    open(a, 'w').write(IR)
    subprocess.check_call([sys.executable, os.path.join(os.path.dirname(__file__), '../tools/linux_align.py'), a, b])
    out = open(b).read()
assert 'zeroinitializer, align 4' in out and 'ptr align 4 %2, ptr align 16 %20' in out and 'ptr %3, align 4' in out, out

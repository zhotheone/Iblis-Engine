// The item filter's rules, read from a file in Project Diablo 2's filter language (docs/MODDING.md, "Item filter").
#pragma once
#include <memory>
#include <string>
#include <vector>
#include "../include/IblisItemFilter.h"

struct ItemFilterProgram;

struct ItemFilter
{
    std::shared_ptr<const ItemFilterProgram> pProgram;
    std::vector<std::string> aLevels;    // the strictness levels' names, from 1
    int nRules = 0;
    std::vector<std::string> aErrors;    // "line 12: ...": those lines are left out
};

ItemFilter ItemFilterRead(const std::string& sText);
void ItemFilterRun(const ItemFilter& tFilter, int nLevel, const IblisFilterItem& tItem, IblisFilterResult& tResult);

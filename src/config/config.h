#pragma once

#include "common/types.h"
#include <string>

namespace qs {

AppConfig LoadConfig(const std::wstring& path = L"");
bool SaveConfig(const AppConfig& cfg, const std::wstring& path = L"");

} // namespace qs

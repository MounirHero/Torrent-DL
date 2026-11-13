#pragma once
#include <string>
namespace psplay { namespace secret { inline std::string seal(const std::string &s) { return s; } inline std::string open(const std::string &s) { return s; } } }

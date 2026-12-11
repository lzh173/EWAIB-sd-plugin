// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <complex>
#include <fstream>
#include <string>
#include <vector>
namespace ewaib {
// Strict offline subset of SatDump baseband_format names. Containers are rejected.
class IQSource {
    std::ifstream file;
    std::string format;
    std::size_t stride;
public:
    IQSource(const std::string& path, const std::string& format);
    std::vector<std::complex<float>> read(std::size_t count);
};
}

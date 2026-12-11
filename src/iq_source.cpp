// SPDX-License-Identifier: GPL-3.0-only
#include "iq_source.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <stdexcept>
namespace ewaib {
IQSource::IQSource(const std::string& path,const std::string& f):file(path,std::ios::binary),format(f) {
    if(f=="cf32")stride=8;else if(f=="cs16")stride=4;else if(f=="cs8"||f=="cu8")stride=2;
    else throw std::invalid_argument("offline input supports raw cf32/cs16/cs8/cu8 only; convert ZIQ/WAV first");
    if(!file)throw std::runtime_error("cannot open baseband");
}
std::vector<std::complex<float>> IQSource::read(std::size_t count) {
    if(!count||count>1048576)throw std::invalid_argument("invalid IQ block size");
    std::vector<unsigned char> b(count*stride);file.read(reinterpret_cast<char*>(b.data()),b.size());
    const auto n=static_cast<std::size_t>(file.gcount());
    if(n%stride||file.bad())throw std::runtime_error("truncated IQ pair or baseband I/O failure");
    std::vector<std::complex<float>> out(n/stride);
    for(std::size_t i=0;i<out.size();++i) {
        float v[2]{};
        for(int j=0;j<2;++j) {
            const auto p=b.data()+i*stride+j*stride/2;
            if(format=="cf32") {std::uint32_t u=std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);std::memcpy(&v[j],&u,4);}
            else if(format=="cs16") { const int u=int(p[0])|(int(p[1])<<8);v[j]=(u>=32768?u-65536:u)/32767.f; }
            else if(format=="cs8") v[j]=(p[0]>=128?int(p[0])-256:int(p[0]))/127.f;
            else v[j]=(int(p[0])-127)/127.f;
            if(!std::isfinite(v[j]))throw std::runtime_error("non-finite IQ sample");
        }
        out[i]={v[0],v[1]};
    }
    return out;
}
}

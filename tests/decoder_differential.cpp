// Standalone correctness checks for internal numerical kernels. Do not link ewaib_core.
// g++ -std=c++17 -O3 -DNDEBUG -pthread -Ivendor/lora tests/decoder_differential.cpp -o differential
// The scalar resampling oracle deliberately has no cache/interior fast path.
#include "../vendor/lora/lora_decoder.cpp"
#include <cstring>
#include <iostream>
#include <sstream>

using Complex = std::complex<float>;
static std::vector<Complex> scalar_resample(const std::vector<Complex>& x, double fs,
    double bw, std::size_t first, std::size_t last, bool inverted, double cfo) {
    constexpr double p = 3.14159265358979323846;
    const double out_fs = 2 * bw;
    std::vector<Complex> y(static_cast<std::size_t>(std::ceil((last-first)*out_fs/fs))+2);
    const double cutoff = std::min(1., bw/fs)*.98;
    for (std::size_t i=0; i<y.size(); ++i) {
        const double t=first+i*fs/out_fs;
        const auto center=static_cast<std::int64_t>(std::floor(t));
        Complex acc(0,0); double weight=0;
        for (int tap=-16; tap<=16; ++tap) {
            const auto index=center+tap;
            if(index<0 || static_cast<std::uint64_t>(index)>=x.size()) continue;
            const double d=t-index, z=p*cutoff*d;
            const double sinc=std::abs(z)<1e-9?1.:std::sin(z)/z;
            const double window=.5+.5*std::cos(p*d/17.);
            const double h=cutoff*sinc*window;
            auto v=x[static_cast<std::size_t>(index)];
            if(inverted) v=std::conj(v);
            acc+=v*static_cast<float>(h); weight+=h;
        }
        if(std::abs(weight)>1e-8) acc/=static_cast<float>(weight);
        if(cfo!=0) acc*=std::polar(1.f,static_cast<float>(-2*p*cfo*t/fs));
        y[i]=acc;
    }
    return y;
}
static void scalar_fft(std::vector<Complex>& a) {
    constexpr double p=3.14159265358979323846;
    const auto n=a.size();
    for(std::size_t i=1,j=0;i<n;++i) {
        auto b=n>>1; for(;j&b;b>>=1) j^=b; j^=b;
        if(i<j) std::swap(a[i],a[j]);
    }
    for(std::size_t len=2;len<=n;len<<=1) {
        const auto step=std::polar(1.f,static_cast<float>(-2*p/len));
        for(std::size_t i=0;i<n;i+=len) {
            Complex w(1,0);
            for(std::size_t j=0;j<len/2;++j) {
                const auto u=a[i+j], v=w*a[i+j+len/2];
                a[i+j]=u+v; a[i+j+len/2]=u-v; w*=step;
            }
        }
    }
}
static void compare_exact(const std::vector<Complex>& expected,const std::vector<Complex>& actual,
                  const std::string& context) {
    if(expected.size()!=actual.size()) throw std::runtime_error("size mismatch: "+context);
    for(std::size_t i=0;i<expected.size();++i) {
        if(std::memcmp(&expected[i],&actual[i],sizeof(Complex))) {
            // Sign of an exact zero does not change peaks, CRC, or sample values.
            if(expected[i]==actual[i]) continue;
            std::ostringstream s; s<<"numerical mismatch: "<<context<<" output="<<i
                <<" expected="<<std::hexfloat<<expected[i]<<" actual="<<actual[i];
            throw std::runtime_error(s.str());
        }
    }
}
int main() { try {
    unsigned state=0x12345678;
    auto random=[&] {state=state*1664525u+1013904223u;return (int(state>>8)-8388608)/8388608.f;};
    if(std::string(lora::fft_backend_name())=="Portable FFT") {
        for(int size=128;size<=131072;size*=2) for(int pass=0;pass<3;++pass) {
            std::vector<Complex> a(size); for(auto& v:a) v={random(),random()};
            auto b=a; scalar_fft(a); lora::fft(b); compare_exact(a,b,"FFT size="+std::to_string(size));
        }
        std::cout<<"PASS portable FFT 128..131072 (3 deterministic random inputs each)\n";
    } else {
        // Direct double-precision DFT avoids treating the portable float
        // recurrence as a bitwise oracle for FFTW's different operation order.
        constexpr double pi=3.14159265358979323846;
        for(int size:{128,256,512}) for(int pass=0;pass<3;++pass) {
            std::vector<Complex> input(size); for(auto& v:input) v={random(),random()};
            auto actual=input; lora::fft(actual);
            double squared_error=0, squared_reference=0;
            for(int k=0;k<size;++k) {
                std::complex<double> expected{};
                for(int j=0;j<size;++j)
                    expected+=std::complex<double>(input[j])*std::polar(1.,-2*pi*k*j/size);
                squared_error+=std::norm(std::complex<double>(actual[k])-expected);
                squared_reference+=std::norm(expected);
            }
            if(std::sqrt(squared_error/squared_reference)>2e-6)
                throw std::runtime_error("FFTW/direct DFT relative RMS error");
        }
        for(int size=128;size<=131072;size*=2) {
            std::vector<Complex> tone(size);
            for(int j=0;j<size;++j)
                tone[j]=Complex(std::polar(1.,2*pi*7*j/size));
            lora::fft(tone);
            for(int k=0;k<size;++k) {
                const Complex expected=k==7?Complex(float(size),0):Complex{};
                if(std::abs(tone[k]-expected)>size*2e-6)
                    throw std::runtime_error("FFTW analytic tone mismatch size="+std::to_string(size));
            }
        }
        std::cout<<"PASS "<<lora::fft_backend_name()
                 <<" direct double DFT / analytic tones 128..131072\n";
    }
    unsigned cases=0;
    for(int input_kind=0;input_kind<3;++input_kind) {
        std::vector<Complex> iq(12000);
        if(input_kind==0) for(auto& v:iq) v={random(),random()};
        if(input_kind==1) { iq[0]={1,-1}; iq[6000]={-.5f,.25f}; iq.back()={.1f,.8f}; }
        for(double fs:{1500000.,2880000.,3000000.,1625000.,2880001.})
        for(std::size_t first:{std::size_t(0),std::size_t(1),std::size_t(15),std::size_t(16),
                              std::size_t(31),std::size_t(32),std::size_t(1023),std::size_t(8190)})
        for(bool inverted:{false,true}) for(double cfo:{0.,12345.}) {
            std::vector<Complex> actual;
            for(auto last:{first+128,std::size_t(10000),std::size_t(12000)}) {
                lora::resample_append(iq,fs,812500,first,last,inverted,cfo,actual);
                auto expected=scalar_resample(iq,fs,812500,first,last,inverted,cfo);
                compare_exact(expected,actual,"resample fs="+std::to_string(fs)+" first="+std::to_string(first)
                    +" last="+std::to_string(last)+" inverted="+std::to_string(inverted)
                    +" cfo="+std::to_string(cfo)+" input_kind="+std::to_string(input_kind));
                auto before=actual;
                lora::resample_append(iq,fs,812500,first,first+64,inverted,cfo,actual);
                compare_exact(before,actual,"smaller append must preserve available samples");
                ++cases;
            }
        }
    }
    std::cout<<"PASS exact nonzero resampling values / signed-zero equivalent: "<<cases
             <<" cases; random/impulse/zero, 5 rates, edges, append/shrink, IQ/CFO\n";
    auto ref=lora::reference(256,1625000,812500,128);
    std::vector<Complex> y(256,{1,0}); lora::Fine fine(y,ref,4096);
    if(fine.peak(256)!=-1) throw std::runtime_error("invalid position accepted");
    y.resize(512,{1,0}); const auto peak=fine.peak_with_snr(256);
    if(peak.first<0 || peak!=fine.peak_with_snr(256.1) || fine.peak(256,256)!=-1)
        throw std::runtime_error("memo growth/rounded key/logical limit changed");
    std::cout<<"PASS successful-only peak memo, append growth, rounded key, logical bounds\n";
    return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; } }

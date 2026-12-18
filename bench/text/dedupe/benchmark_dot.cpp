// Standalone pre-freeze experiment; neither reduction replaces production code.
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <vector>
using Vector=std::array<float,768>;
__attribute__((noinline)) double serial(const Vector &a,const Vector &b) {
    double sum=0;
    for (size_t d=0;d<a.size();++d) sum+=double(a[d])*b[d];
    return sum;
}
__attribute__((noinline)) double lanes(const Vector &a,const Vector &b) {
    std::array<double,4> sums{};
    for (size_t d=0;d<a.size();d+=4)
        for (size_t lane=0;lane<4;++lane) sums[lane]+=double(a[d+lane])*b[d+lane];
    return ((sums[0]+sums[1])+sums[2])+sums[3];
}
int main() {
    std::vector<Vector> vectors(1024);
    unsigned seed=17;
    for (auto &v:vectors) for (auto &x:v) {seed=1664525*seed+1013904223; x=std::ldexp(float(int(seed>>8)-8388608)/8388617.0f,int(seed&31)-16);}
    double maximum=0; size_t changed=0;
    for (size_t i=0;i<1024;++i) {
        double delta=std::abs(serial(vectors[i],vectors[(i+1)%1024])-lanes(vectors[i],vectors[(i+1)%1024]));
        maximum=std::max(maximum,delta); changed+=delta!=0;
    }
    auto measure=[&](auto function) {
        volatile double sink=0;
        auto start=std::chrono::steady_clock::now();
        for (size_t i=0;i<2000000;++i) sink=sink+function(vectors[i%1024],vectors[(i/1024+1)%1024]);
        return std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    };
    std::cout.precision(17);
    std::cout<<"{\"pairs\":2000000,\"dimension\":768,\"serial_seconds\":"<<measure(serial)
             <<",\"four_lane_seconds\":"<<measure(lanes)<<",\"changed_pairs_of_1024\":"<<changed
             <<",\"max_absolute_delta\":"<<maximum<<"}\n";
}

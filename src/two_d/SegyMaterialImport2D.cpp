#include "Seis2D/SegyMaterialImport2D.hpp"
#include <bit>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace Seis2D::Curvilinear {
namespace {
std::uint16_t u16(const unsigned char *p) { return std::uint16_t(p[0] << 8 | p[1]); }
std::uint32_t u32(const unsigned char *p) { return (std::uint32_t(p[0])<<24)|(std::uint32_t(p[1])<<16)|(std::uint32_t(p[2])<<8)|p[3]; }
float value(const unsigned char *p, int format) {
    const auto bits=u32(p);
    if(format==5)return std::bit_cast<float>(bits);
    const int sign=bits>>31?-1:1, exponent=int((bits>>24)&0x7f)-64;
    return static_cast<float>(sign*(double(bits&0x00ffffffu)/16777216.0)*std::pow(16.0,exponent));
}
struct Raw { int nx{},nz{}; std::vector<float> a; };
Raw readOne(const std::filesystem::path& path) {
    std::ifstream in(path,std::ios::binary|std::ios::ate);if(!in)throw std::runtime_error("Cannot open SEG-Y model: "+path.string());
    const auto end=in.tellg();if(end<3600)throw std::runtime_error("SEG-Y model is shorter than its headers: "+path.string());
    std::vector<unsigned char>b(static_cast<std::size_t>(end));in.seekg(0);in.read(reinterpret_cast<char*>(b.data()),static_cast<std::streamsize>(b.size()));
    if(!in)throw std::runtime_error("Could not read SEG-Y model: "+path.string());
    const int format=u16(b.data()+3224),nz=u16(b.data()+3220);if(format!=1&&format!=5)throw std::runtime_error("Only IBM float and IEEE float SEG-Y are supported.");
    if(nz<=0)throw std::runtime_error("SEG-Y binary header has no samples per trace.");
    Raw r;r.nz=nz;std::size_t pos=3600;std::vector<float> traceMajor;
    while(pos+240+std::size_t(nz)*4<=b.size()) {const int ns=u16(b.data()+pos+114);if(ns&&ns!=nz)throw std::runtime_error("Inconsistent SEG-Y trace sample counts.");++r.nx;pos+=240;
      for(int z=0;z<nz;++z)traceMajor.push_back(value(b.data()+pos+std::size_t(z)*4,format));pos+=std::size_t(nz)*4;}
    if(!r.nx||pos!=b.size())throw std::runtime_error("Incomplete or unsupported SEG-Y trace layout.");
    r.a.resize(traceMajor.size());for(int x=0;x<r.nx;++x)for(int z=0;z<nz;++z)r.a[std::size_t(x)+std::size_t(r.nx)*z]=traceMajor[std::size_t(x)*nz+z];return r;
}
}
bool readSegyMaterialGrid(const std::filesystem::path& vpPath,const std::filesystem::path& vsPath,const std::filesystem::path& rhoPath,const SegyMaterialImportOptions&o,ImportedMaterialGrid& dst,std::string& error){
 error.clear();try{if(!(std::isfinite(o.dx)&&std::isfinite(o.dz)&&o.dx>0&&o.dz>0&&std::isfinite(o.x0)&&std::isfinite(o.z0)))throw std::runtime_error("Grid origin and spacing must be finite; spacing must be positive.");
 auto vp=readOne(vpPath),vs=readOne(vsPath),rho=readOne(rhoPath);if(vp.nx!=vs.nx||vp.nx!=rho.nx||vp.nz!=vs.nz||vp.nz!=rho.nz)throw std::runtime_error("Vp, Vs and density SEG-Y dimensions must match.");
 if(std::size_t(vp.nx)*vp.nz>100000000)throw std::runtime_error("Material grid exceeds the 100 million cell import limit.");
 for(std::size_t q=0;q<vp.a.size();++q){auto&a=vp.a[q];auto&b=vs.a[q];auto&c=rho.a[q];if(o.densityInGPerCm3&&c>0)c*=1000.f;if(a==0&&b==0&&c==0)continue;if(!(std::isfinite(a)&&std::isfinite(b)&&std::isfinite(c)&&a>0&&b>0&&c>0&&double(a)*a>4*double(b)*b/3))throw std::runtime_error("Imported material contains nonphysical or inconsistent masked samples.");}
 std::vector<float> surfaceDepth(vp.nx);
 for(int x=0;x<vp.nx;++x){bool solid=false;int first=-1;for(int z=0;z<vp.nz;++z){const auto q=std::size_t(x)+std::size_t(vp.nx)*z;const bool air=vp.a[q]==0;if(air&&solid)throw std::runtime_error("Air mask must be a contiguous zero prefix in each SEG-Y trace.");if(!air&&!solid){solid=true;first=z;}}if(first<0)throw std::runtime_error("SEG-Y trace has no valid Vp samples.");surfaceDepth[x]=static_cast<float>(o.z0+first*o.dz);}
 ImportedMaterialGrid next;next.nx=vp.nx;next.nz=vp.nz;next.dx=o.dx;next.dz=o.dz;next.x0=o.x0;next.z0=o.z0;next.sourceVp=vpPath.string();next.sourceVs=vsPath.string();next.sourceDensity=rhoPath.string();next.vp=std::move(vp.a);next.vs=std::move(vs.a);next.density=std::move(rho.a);next.surfaceDepth=std::move(surfaceDepth);
 dst=std::move(next);
 }catch(const std::exception&e){error=e.what();return false;}return true;
}
} // namespace Seis2D::Curvilinear

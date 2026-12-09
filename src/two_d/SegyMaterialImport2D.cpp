#include "Seis2D/SegyMaterialImport2D.hpp"
#include <bit>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace Seis2D::Curvilinear {
namespace {
constexpr std::size_t maxCells = 100000000;
void require(bool ok, const char *message) { if (!ok) throw std::runtime_error(message); }
std::uint16_t u16(const unsigned char *p) { return std::uint16_t(p[0] << 8 | p[1]); }
std::uint32_t u32(const unsigned char *p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) |
           (std::uint32_t(p[2]) << 8) | p[3];
}
float value(const unsigned char *p, int format) {
    const auto bits = u32(p);
    if (format == 5) return std::bit_cast<float>(bits);
    return static_cast<float>((bits >> 31 ? -1 : 1) *
        std::ldexp(double(bits & 0x00ffffffu) / 16777216.0, 4 * (int((bits >> 24) & 0x7f) - 64)));
}
int gridNodes(double extent, double spacing, int minimum) {
    require(std::isfinite(extent) && extent > 0 && std::isfinite(spacing) && spacing > 0,
            "Compute spacing and physical extent must be finite and positive.");
    const double intervals = std::floor(extent / spacing + 1e-9);
    require(std::isfinite(intervals) && intervals >= minimum - 1 && intervals <= 16383,
            "Compute spacing must produce 16..16384 acoustic nodes (8..16384 elastic) on each axis.");
    return int(intervals) + 1;
}
struct Raw { int nx{}, nz{}; std::vector<float> a; };
Raw readOne(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    require(bool(in), "Cannot open SEG-Y model file.");
    const auto end = in.tellg();
    require(end >= 3600, "SEG-Y model is shorter than its headers.");
    std::array<unsigned char, 3600> header{};
    in.seekg(0); in.read(reinterpret_cast<char *>(header.data()), header.size());
    require(bool(in), "Cannot read SEG-Y model header.");
    const int format = u16(header.data() + 3224), nz = u16(header.data() + 3220);
    require(format == 1 || format == 5, "SEG-Y models require big-endian IBM32 or IEEE32 samples.");
    require(nz >= 2, "SEG-Y material requires at least two samples per trace.");
    const auto extended = std::bit_cast<std::int16_t>(u16(header.data() + 3504));
    require(extended >= 0, "Unknown-count SEG-Y extended text headers are not supported.");
    const std::uint64_t offset = 3600 + std::uint64_t(extended) * 3200;
    const std::uint64_t size = static_cast<std::uint64_t>(static_cast<std::streamoff>(end));
    const std::uint64_t stride = 240 + std::uint64_t(nz) * 4;
    require(size >= offset && (size - offset) % stride == 0, "Incomplete or unsupported SEG-Y trace layout.");
    const auto nx = (size - offset) / stride;
    require(nx >= 2 && nx <= maxCells / std::size_t(nz),
            "SEG-Y material exceeds the 100 million cell limit or has too few traces.");
    // Check dimensions BEFORE allocating. Stream directly into X-fastest storage.
    Raw r{int(nx), nz, std::vector<float>(std::size_t(nx) * nz)};
    std::vector<unsigned char> record(static_cast<std::size_t>(stride));
    in.seekg(static_cast<std::streamoff>(offset));
    for (int x = 0; x < r.nx; ++x) {
        in.read(reinterpret_cast<char *>(record.data()), static_cast<std::streamsize>(record.size()));
        require(bool(in), "Could not read complete SEG-Y model trace.");
        const int ns = u16(record.data() + 114);
        require(ns == 0 || ns == nz, "Inconsistent SEG-Y trace sample counts.");
        for (int z = 0; z < nz; ++z)
            r.a[std::size_t(x) + std::size_t(r.nx) * z] = value(record.data() + 240 + 4 * z, format);
    }
    return r;
}
bool readGrid(const std::filesystem::path &vpPath, const std::filesystem::path &vsPath,
              const std::filesystem::path &rhoPath, const SegyMaterialImportOptions &o,
              bool shear, ImportedMaterialGrid &dst, std::string &error) {
    error.clear();
    try {
        require(std::isfinite(o.dx) && std::isfinite(o.dz) && o.dx > 0 && o.dz > 0 &&
                    std::isfinite(o.x0) && std::isfinite(o.z0),
                "Grid origin and spacing must be finite; spacing must be positive.");
        auto vp = readOne(vpPath), rho = readOne(rhoPath);
        Raw vs = shear ? readOne(vsPath) : Raw{vp.nx, vp.nz, std::vector<float>(vp.a.size(), 0.f)};
        require(vp.nx == vs.nx && vp.nx == rho.nx && vp.nz == vs.nz && vp.nz == rho.nz,
                "SEG-Y material file dimensions must match.");
        if (o.densityInGPerCm3) for (auto &v : rho.a) v *= 1000.f;
        ImportedMaterialGrid next;
        next.nx = vp.nx; next.nz = vp.nz; next.dx = o.dx; next.dz = o.dz;
        next.x0 = o.x0; next.z0 = o.z0;
        const auto utf8 = [](const std::filesystem::path &p) {
            const auto text = p.u8string();
            return std::string(reinterpret_cast<const char *>(text.data()), text.size());
        };
        next.sourceVp = utf8(vpPath); next.sourceVs = shear ? utf8(vsPath) : std::string{};
        next.sourceDensity = utf8(rhoPath);
        next.sourceDensityInGPerCm3 = o.densityInGPerCm3;
        next.vp = std::move(vp.a); next.vs = std::move(vs.a); next.density = std::move(rho.a);
        next.surfaceDepth.resize(next.nx);
        for (int x = 0; x < next.nx; ++x) {
            int first = 0;
            while (first < next.nz && next.vp[std::size_t(x) + std::size_t(next.nx) * first] == 0) ++first;
            require(first < next.nz, "SEG-Y trace has no valid solid samples.");
            next.surfaceDepth[x] = static_cast<float>(o.z0 + first * o.dz);
        }
        validateImportedMaterialGrid(next, shear);
        dst = std::move(next);
        return true;
    } catch (const std::exception &e) { error = e.what(); return false; }
}
} // namespace

void validateImportedMaterialGrid(const ImportedMaterialGrid &m, bool shear) {
    require(m.nx >= 2 && m.nz >= 2 && std::size_t(m.nx) <= maxCells / std::size_t(m.nz) &&
                std::isfinite(m.x0) && std::isfinite(m.z0) && std::isfinite(m.dx) &&
                std::isfinite(m.dz) && m.dx > 0 && m.dz > 0,
            "Imported SEG-Y grid has invalid dimensions, origin or spacing.");
    const auto count = std::size_t(m.nx) * m.nz;
    require(m.vp.size() == count && m.vs.size() == count && m.density.size() == count &&
                m.surfaceDepth.size() == std::size_t(m.nx), "Imported SEG-Y material arrays are incomplete.");
    require(std::isfinite(m.x0 + (m.nx - 1) * m.dx) && std::isfinite(m.z0 + (m.nz - 1) * m.dz),
            "Imported SEG-Y coordinate extent overflows.");
    for (int x = 0; x < m.nx; ++x) {
        require(std::isfinite(m.surfaceDepth[x]), "Imported surface contains nonfinite depths.");
        const double index = (m.surfaceDepth[x] - m.z0) / m.dz;
        require(index >= -.01 && index <= m.nz - 1 + .01, "Imported surface is outside the SEG-Y depth range.");
        const int first = int(std::llround(index));
        require(std::abs(index - first) < .01, "Surface depth is not aligned to a solid SEG-Y sample.");
        for (int z = 0; z < m.nz; ++z) {
            const auto q = std::size_t(x) + std::size_t(m.nx) * z;
            const double vp = m.vp[q], vs = m.vs[q], rho = m.density[q];
            if (z < first) {
                require(vp == 0 && vs == 0 && rho == 0, "SEG-Y air masks must match and form a zero prefix.");
            } else {
                require(std::isfinite(vp) && vp > 0 && std::isfinite(rho) && rho > 0 &&
                            std::isfinite(vs) && vs >= 0 && (!shear || (vs > 0 && vp * vp > 4 * vs * vs / 3)),
                        "Invalid solid material, mismatched masks or an interior air hole in SEG-Y model.");
            }
        }
    }
}
void validateImportedMaterialExtent(const Parameters &p, bool shear) {
    if (!p.useImportedMaterial) return;
    require(bool(p.importedMaterial), "SEG-Y material selected but no material grid is loaded.");
    const auto &m = *p.importedMaterial;
    validateImportedMaterialGrid(m, shear);
    require(p.surfaceDatum == 0 && p.surfaceSamples.size() == std::size_t(m.nx),
            "SEG-Y terrain must retain its shared local datum and original surface samples.");
    for (int x = 0; x < m.nx; ++x)
        require(std::abs(p.surfaceSamples[x][0] - (m.x0 + x * m.dx)) < 1e-6 &&
                    std::abs(p.surfaceSamples[x][1] + m.surfaceDepth[x]) < 1e-6,
                "SEG-Y terrain was modified independently of its air mask; reimport the model.");
    require(p.importedSurface && !p.layered && !p.attenuation.enabled,
            "SEG-Y material requires its imported terrain, no layer table and no Q fitting.");
    require(m.x0 <= 1e-9 && m.x0 + (m.nx - 1) * m.dx + 1e-6 >= (p.nx - 1) * p.spacing &&
                m.z0 + (m.nz - 1) * m.dz + 1e-6 >= (p.nz - 1) * p.spacing,
            "SEG-Y material does not cover the target extent; reduce dimensions or spacing.");
}
bool readSegyMaterialGrid(const std::filesystem::path &vp, const std::filesystem::path &vs,
                          const std::filesystem::path &rho, const SegyMaterialImportOptions &o,
                          ImportedMaterialGrid &dst, std::string &error) {
    return readGrid(vp, vs, rho, o, true, dst, error);
}
bool readAcousticSegyMaterialGrid(const std::filesystem::path &vp, const std::filesystem::path &rho,
                                  const SegyMaterialImportOptions &o, ImportedMaterialGrid &dst, std::string &error) {
    return readGrid(vp, {}, rho, o, false, dst, error);
}
bool resampleImportedMaterialGrid(const Parameters &current, double spacing, bool acoustic,
                                  Parameters &dst, std::string &error) {
    error.clear();
    try {
        require(current.useImportedMaterial && bool(current.importedMaterial), "Load a SEG-Y material grid before resampling.");
        require(current.nx >= 2 && current.nz >= 2 && std::isfinite(current.spacing) && current.spacing > 0,
                "Current computation grid is invalid.");
        validateImportedMaterialExtent(current, !acoustic);
        auto next = current;
        const int minimum = acoustic ? 16 : 8;
        next.nx = gridNodes((current.nx - 1) * current.spacing, spacing, minimum);
        next.nz = gridNodes((current.nz - 1) * current.spacing, spacing, minimum);
        next.spacing = spacing;
        // Keep acquisition positions in the same computational distance coordinates,
        // rounded to available nodes; automatic surface lines are synchronized by the UI.
        const auto index = [&](int old, int low, int high) {
            return int(std::llround(std::clamp(old * current.spacing / spacing, double(low), double(high))));
        };
        const int margin = acoustic ? 1 : current.source.kind == SeisWave::SourceKind::IsotropicMoment ? 5 : 2;
        require(next.nx > 2 * margin && next.nz > 2 * margin, "Resampled grid cannot fit the source stencil.");
        next.sourceX = current.sourceX < 0 ? -1 : index(current.sourceX, margin, next.nx - 1 - margin);
        next.sourceZ = index(current.sourceZ, acoustic ? 1 : margin == 5 ? 5 : 0, next.nz - 1 - margin);
        next.receiverStart = index(current.receiverStart, 0, next.nx - 1);
        next.receiverDepth = index(current.receiverDepth, acoustic ? 1 : 0, next.nz - (acoustic ? 2 : 1));
        next.receiverStride = index(current.receiverStride, 1, next.nx - 1);
        next.receiverCount = std::clamp(current.receiverCount, 1,
            std::min(acoustic ? 4096 : 1024, 1 + (next.nx - 1 - next.receiverStart) / next.receiverStride));
        if (next.flattenDepth > 0) next.flattenDepth = std::min(next.flattenDepth, (next.nz - 1) * spacing);
        validateImportedMaterialExtent(next, !acoustic);
        dst = std::move(next);
        return true;
    } catch (const std::exception &e) { error = e.what(); return false; }
}
bool stageSegyMaterialGrid(ImportedMaterialGrid &&input, const Parameters &current, bool acoustic,
                          Parameters &dst, std::string &error, double computeSpacing) {
    error.clear();
    try {
        require(std::isfinite(computeSpacing) && computeSpacing >= 0, "Compute spacing must be positive, or zero to use source dx.");
        validateImportedMaterialGrid(input, !acoustic);
        auto next = current;
        auto m = std::make_shared<ImportedMaterialGrid>(std::move(input));
        const double datum = m->surfaceDepth.front();
        m->z0 -= datum; m->x0 = 0;
        for (auto &v : m->surfaceDepth) v = static_cast<float>(v - datum);
        const double bottom = m->z0 + (m->nz - 1) * m->dz;
        const int minAxis = acoustic ? 16 : 8;
        next.spacing = computeSpacing > 0 ? computeSpacing : m->dx;
        next.nx = gridNodes((m->nx - 1) * m->dx, next.spacing, minAxis);
        next.nz = gridNodes(bottom, next.spacing, minAxis);
        next.importedMaterial = m; next.useImportedMaterial = true;
        next.layered = false; next.attenuation.enabled = false;
        next.importedSurface = true; next.surfaceDatum = 0; next.flattenDepth = 0;
        next.surfaceSamples.clear();
        for (int x = 0; x < m->nx; ++x) next.surfaceSamples.push_back({x * m->dx, -m->surfaceDepth[x]});
        const auto q = std::size_t(std::llround((m->surfaceDepth[0] - m->z0) / m->dz)) * m->nx;
        next.vp = m->vp[q]; next.vs = m->vs[q]; next.density = m->density[q];
        validateImportedMaterialExtent(next, !acoustic);
        dst = std::move(next);
        return true;
    } catch (const std::exception &e) { error = e.what(); return false; }
}
} // namespace Seis2D::Curvilinear

#include "Seis2D/SegyMaterialImport2D.hpp"
#include "SegyModelReference2D.hpp"
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#endif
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
class SourceHash {
#ifdef _WIN32
    BCRYPT_HASH_HANDLE handle{};
#else
    EVP_MD_CTX *handle{};
#endif
  public:
    SourceHash() {
#ifdef _WIN32
        require(BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &handle, nullptr, 0, nullptr, 0, 0) >= 0,
                "Cannot initialize SHA-256.");
#else
        handle = EVP_MD_CTX_new();
        if (!handle || EVP_DigestInit_ex(handle, EVP_sha256(), nullptr) != 1) {
            EVP_MD_CTX_free(handle);
            throw std::runtime_error("Cannot initialize SHA-256.");
        }
#endif
    }
    SourceHash(const SourceHash &) = delete;
    SourceHash &operator=(const SourceHash &) = delete;
    ~SourceHash() {
#ifdef _WIN32
        BCryptDestroyHash(handle);
#else
        EVP_MD_CTX_free(handle);
#endif
    }
    void update(unsigned char *data, std::size_t size) {
#ifdef _WIN32
        require(BCryptHashData(handle, data, static_cast<ULONG>(size), 0) >= 0, "SHA-256 update failed.");
#else
        require(EVP_DigestUpdate(handle, data, size) == 1, "SHA-256 update failed.");
#endif
    }
    std::string finish() {
        unsigned char bytes[32]{};
#ifdef _WIN32
        require(BCryptFinishHash(handle, bytes, sizeof(bytes), 0) >= 0, "SHA-256 failed.");
#else
        require(EVP_DigestFinal_ex(handle, bytes, nullptr) == 1, "SHA-256 failed.");
#endif
        constexpr char hex[] = "0123456789abcdef";
        std::string result;
        for (auto b : bytes) { result += hex[b >> 4]; result += hex[b & 15]; }
        return result;
    }
};
struct Raw { int nx{}, nz{}; std::vector<float> a; std::string digest; };
// Header-only inspection is shared by preflight and decoding. No sample array
// is allocated until every selected component has a compatible layout.
struct Layout {
    int nx{}, nz{}, format{};
    std::uint64_t offset{}, stride{}, bytes{};
    bool operator==(const Layout &) const = default;
};
std::string fileLabel(const std::filesystem::path &path) {
    const auto u = path.u8string();
    return std::string(reinterpret_cast<const char *>(u.data()), u.size());
}
Layout inspect(std::ifstream &in, SourceHash *hash = nullptr) {
    in.seekg(0, std::ios::end);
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
    if (hash) {
        hash->update(header.data(), header.size());
        for (int i = 0; i < extended; ++i) {
            in.read(reinterpret_cast<char *>(header.data()), 3200);
            require(bool(in), "Incomplete extended SEG-Y text header.");
            hash->update(header.data(), 3200);
        }
    }
    return {int(nx), nz, format, offset, stride, size};
}
Layout inspectFile(const std::filesystem::path &path) {
    try {
        std::ifstream in(path, std::ios::binary);
        require(bool(in), "Cannot open SEG-Y model file.");
        return inspect(in);
    } catch (const std::exception &e) {
        throw std::runtime_error(fileLabel(path) + ": " + e.what());
    }
}
void report(SegyImportProgress *progress, int percent = -1) {
    if (!progress) return;
    if (progress->cancel.load()) throw std::runtime_error("SEG-Y import cancelled.");
    if (percent >= 0) progress->percent.store(percent);
}
Raw readOne(const std::filesystem::path &path, const Layout &expected,
            SegyImportProgress *progress, int first, int last) {
    report(progress, first);
    try {
        std::ifstream in(path, std::ios::binary);
        require(bool(in), "Cannot open SEG-Y model file.");
        SourceHash hash;
        const auto layout = inspect(in, &hash);
        require(layout == expected, "SEG-Y layout changed after preflight; retry importing stable files.");
        Raw r{layout.nx, layout.nz, std::vector<float>(std::size_t(layout.nx) * layout.nz)};
        std::vector<unsigned char> record(static_cast<std::size_t>(layout.stride));
        in.seekg(static_cast<std::streamoff>(layout.offset));
        for (int x = 0; x < r.nx; ++x) {
            if (progress && x % 32 == 0)
                report(progress, first + int(std::int64_t(x) * (last - first) / r.nx));
            in.read(reinterpret_cast<char *>(record.data()), static_cast<std::streamsize>(record.size()));
            const int ns = u16(record.data() + 114);
            if (!in || (ns != 0 && ns != r.nz))
                throw std::runtime_error("Trace " + std::to_string(x + 1) +
                    (!in ? ": incomplete record." : ": sample count differs from the binary header."));
            hash.update(record.data(), record.size());
            for (int z = 0; z < r.nz; ++z)
                r.a[std::size_t(x) + std::size_t(r.nx) * z] = value(record.data() + 240 + 4 * z, layout.format);
        }
        require(in.peek() == std::char_traits<char>::eof(), "SEG-Y file grew during import.");
        r.digest = hash.finish();
        return r;
    } catch (const std::exception &e) {
        throw std::runtime_error(fileLabel(path) + ": " + e.what());
    }
}
bool readGrid(const std::filesystem::path &vpPath, const std::filesystem::path &vsPath,
              const std::filesystem::path &rhoPath, const SegyMaterialImportOptions &o,
              bool shear, ImportedMaterialGrid &dst, std::string &error) {
    error.clear();
    try {
        require(std::isfinite(o.dx) && std::isfinite(o.dz) && o.dx > 0 && o.dz > 0 &&
                    std::isfinite(o.x0) && std::isfinite(o.z0),
                "Grid origin and spacing must be finite; spacing must be positive.");
        auto *progress = o.progress;
        report(progress, 0);
        const auto vpLayout = inspectFile(vpPath), rhoLayout = inspectFile(rhoPath);
        const auto vsLayout = shear ? inspectFile(vsPath) : vpLayout;
        const auto compatible = [&](const Layout &other, const std::filesystem::path &path) {
            if (vpLayout.nx != other.nx || vpLayout.nz != other.nz)
                throw std::runtime_error(fileLabel(path) + ": grid " + std::to_string(other.nx) +
                    " x " + std::to_string(other.nz) + " differs from Vp grid " +
                    std::to_string(vpLayout.nx) + " x " + std::to_string(vpLayout.nz) +
                    ". No material samples have been decoded.");
        };
        compatible(rhoLayout, rhoPath);
        if (shear) compatible(vsLayout, vsPath);
        if (progress) {
            // Acoustic models also store a zero Vs array. Include both surface representations.
            const auto nx = std::uint64_t(vpLayout.nx);
            const auto bytes = progress->metadataBytes + nx * vpLayout.nz * 3 * sizeof(float) + vpLayout.stride +
                               nx * (sizeof(float) + sizeof(std::array<double, 2>));
            progress->bytes.store(bytes);
            if (progress->limit && bytes > progress->limit)
                throw std::runtime_error("SEG-Y import needs ~" + std::to_string((bytes + 1048575) / 1048576) +
                    " MiB, above available import budget (" + std::to_string(progress->limit / 1048576) + " MiB).");
        }
        const int vpEnd = shear ? 29 : 43;
        auto vp = readOne(vpPath, vpLayout, progress, 1, vpEnd);
        auto rho = readOne(rhoPath, rhoLayout, progress, vpEnd, shear ? 57 : 85);
        Raw vs = shear ? readOne(vsPath, vsLayout, progress, 57, 85)
                       : Raw{vp.nx, vp.nz, std::vector<float>(vp.a.size(), 0.f)};
        report(progress, 85);
        if (o.densityInGPerCm3) for (auto &v : rho.a) v *= 1000.f;
        report(progress, 86);
        ImportedMaterialGrid next;
        next.nx = vp.nx; next.nz = vp.nz; next.dx = o.dx; next.dz = o.dz;
        next.x0 = o.x0; next.z0 = o.z0;
        const auto utf8 = [](const std::filesystem::path &p) {
            const auto text = std::filesystem::absolute(p).lexically_normal().u8string();
            return std::string(reinterpret_cast<const char *>(text.data()), text.size());
        };
        next.sourceVp = utf8(vpPath); next.sourceVs = shear ? utf8(vsPath) : std::string{};
        next.sourceDensity = utf8(rhoPath);
        next.sourceSha256 = {vp.digest, vs.digest, rho.digest};
        next.sourceX0 = o.x0;
        next.sourceZ0 = o.z0;
        next.sourceDensityInGPerCm3 = o.densityInGPerCm3;
        next.vp = std::move(vp.a); next.vs = std::move(vs.a); next.density = std::move(rho.a);
        next.surfaceDepth.resize(next.nx);
        for (int x = 0; x < next.nx; ++x) {
            if (x % 32 == 0) report(progress);
            int first = 0;
            while (first < next.nz && next.vp[std::size_t(x) + std::size_t(next.nx) * first] == 0) ++first;
            require(first < next.nz, "SEG-Y trace has no valid solid samples.");
            next.surfaceDepth[x] = static_cast<float>(o.z0 + first * o.dz);
        }
        report(progress, 89);
        validateImportedMaterialGrid(next, shear, progress);
        report(progress, 92);
        dst = std::move(next);
        return true;
    } catch (const std::exception &e) { error = e.what(); return false; }
}
} // namespace

void validateImportedMaterialGrid(const ImportedMaterialGrid &m, bool shear, SegyImportProgress *progress) {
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
        if (x % 32 == 0) report(progress);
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
void validateImportedMaterialExtent(const Parameters &p, bool shear, SegyImportProgress *progress) {
    if (!p.useImportedMaterial) return;
    require(bool(p.importedMaterial), "SEG-Y material selected but no material grid is loaded.");
    const auto &m = *p.importedMaterial;
    validateImportedMaterialGrid(m, shear, progress);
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
        auto &target = next.gridEdit;
        const double h = current.spacing;
        const bool fresh = target.spacing != h;
        if (fresh || target.nx != current.nx) target.width = (current.nx - 1) * h;
        if (fresh || target.nz != current.nz) target.bottom = (current.nz - 1) * h;
        if (fresh || target.sx != current.sourceX) target.shotX = current.sourceX * h;
        if (fresh || target.rx != current.receiverStart) target.receiverX = current.receiverStart * h;
        if (fresh || target.rz != current.receiverDepth) target.receiverEta = current.receiverDepth * h;
        if (fresh || target.dr != current.receiverStride) target.stride = current.receiverStride * h;
        if (fresh || target.count != current.receiverCount) target.requestedCount = current.receiverCount;
        if (fresh || target.appliedFlatten != current.flattenDepth) target.flatten = current.flattenDepth;
        next.nx = gridNodes(target.width, spacing, minimum);
        next.nz = gridNodes(target.bottom, spacing, minimum);
        next.spacing = spacing;
        next.flattenDepth = std::min(target.flatten, (next.nz - 1) * spacing);
        const auto index = [&](double distance, int low, int high) {
            return int(std::llround(std::clamp(distance / spacing, double(low), double(high))));
        };
        const int margin = acoustic ? 1 : current.source.kind == SeisWave::SourceKind::IsotropicMoment ? 5 : 2;
        require(next.nx > 2 * margin && next.nz > 2 * margin, "Resampled grid cannot fit the source stencil.");
        next.sourceX = current.sourceX < 0 ? -1 : index(target.shotX, margin, next.nx - 1 - margin);
        // The shared source index is in computational coordinates. Preserve the
        // local physical burial, including when a new spacing shifts the X node.
        const SurfaceProfile profile(current.surfaceSamples);
        const auto depths = [&](const Parameters &p) {
            const double bottom = (p.nz - 1) * p.spacing;
            double relief = 0;
            if (p.flattenDepth == 0) {
                const int pad = acoustic ? 0 : ghost;
                for (int i = -pad; i < p.nx + pad; ++i)
                    relief = std::max(relief, std::abs(p.surfaceDatum - profile.sample(i * p.spacing)[0]));
            }
            const double d = p.flattenDepth > 0 ? p.flattenDepth :
                std::min(bottom, std::max({.35 * bottom, 6 * p.spacing, 4 * relief + 2 * p.spacing}));
            const int x = p.sourceX < 0 ? p.nx / 2 : p.sourceX;
            const double surface = p.surfaceDatum - profile.sample(x * p.spacing)[0];
            return [d, surface, step = p.spacing](int k) {
                const double eta = k * step, t = std::clamp(eta / d, 0., 1.);
                return eta - surface * std::pow(t, 5) * (126 + t * (-420 + t * (540 + t * (-315 + 70*t))));
            };
        };
        if (fresh || target.sz != current.sourceZ)
            target.burial = depths(current)(current.sourceZ);
        const auto depth = depths(next);
        int lo = acoustic ? 1 : margin == 5 ? 5 : 0, hi = next.nz - 1 - margin;
        const int first = lo;
        while (lo < hi) {
            const int mid = (lo + hi) / 2;
            if (depth(mid) < target.burial) lo = mid + 1;
            else hi = mid;
        }
        next.sourceZ = lo > first && std::abs(depth(lo-1)-target.burial) < std::abs(depth(lo)-target.burial) ? lo-1 : lo;
        next.receiverStart = index(target.receiverX, 0, next.nx - 1);
        next.receiverDepth = index(target.receiverEta, acoustic ? 1 : 0, next.nz - (acoustic ? 2 : 1));
        next.receiverStride = index(target.stride, 1, next.nx - 1);
        next.receiverCount = std::clamp(target.requestedCount, 1,
            std::min(acoustic ? 4096 : 1024, 1 + (next.nx - 1 - next.receiverStart) / next.receiverStride));
        target.spacing = spacing;
        target.nx = next.nx; target.nz = next.nz;
        target.sx = next.sourceX; target.sz = next.sourceZ;
        target.rx = next.receiverStart; target.rz = next.receiverDepth;
        target.dr = next.receiverStride; target.count = next.receiverCount;
        target.appliedFlatten = next.flattenDepth;
        validateImportedMaterialExtent(next, !acoustic);
        dst = std::move(next);
        return true;
    } catch (const std::exception &e) { error = e.what(); return false; }
}
// Use the same datum on first import and linked VTS reload. Shifting each
// trace separately would bend horizontal reflectors with the surface.
static void applyFirstTraceDatum(ImportedMaterialGrid &m) {
    const double datum = m.surfaceDepth.front();
    m.z0 -= datum;
    m.x0 = 0;
    for (auto &depth : m.surfaceDepth) depth = static_cast<float>(depth - datum);
}
bool stageSegyMaterialGrid(ImportedMaterialGrid &&input, const Parameters &current, bool acoustic,
                          Parameters &dst, std::string &error, double computeSpacing, SegyImportProgress *progress) {
    error.clear();
    try {
        require(std::isfinite(computeSpacing) && computeSpacing >= 0, "Compute spacing must be positive, or zero to use source dx.");
        validateImportedMaterialGrid(input, !acoustic, progress);
        report(progress, 95);
        auto next = current;
        auto m = std::make_shared<ImportedMaterialGrid>(std::move(input));
        next.gridEdit = {};
        applyFirstTraceDatum(*m);
        const double bottom = m->z0 + (m->nz - 1) * m->dz;
        const int minAxis = acoustic ? 16 : 8;
        next.spacing = computeSpacing > 0 ? computeSpacing : m->dx;
        next.nx = gridNodes((m->nx - 1) * m->dx, next.spacing, minAxis);
        next.nz = gridNodes(bottom, next.spacing, minAxis);
        next.importedMaterial = m; next.useImportedMaterial = true;
        next.layered = false; next.attenuation.enabled = false;
        next.importedSurface = true; next.surfaceDatum = 0; next.flattenDepth = 0;
        next.surfaceSamples.clear();
        next.surfaceSamples.reserve(m->nx);
        for (int x = 0; x < m->nx; ++x) {
            if (x % 1024 == 0) report(progress);
            next.surfaceSamples.push_back({x * m->dx, -m->surfaceDepth[x]});
        }
        const auto q = std::size_t(std::llround((m->surfaceDepth[0] - m->z0) / m->dz)) * m->nx;
        next.vp = m->vp[q]; next.vs = m->vs[q]; next.density = m->density[q];
        validateImportedMaterialExtent(next, !acoustic, progress);
        report(progress, 98);
        dst = std::move(next);
        return true;
    } catch (const std::exception &e) { error = e.what(); return false; }
}

namespace {
constexpr const char *sourceKeys[]{"SegyVp", "SegyVs", "SegyDensity"};
std::filesystem::path checkedPath(const std::string &utf8) {
    require(!utf8.empty() && utf8.size() <= 32768 && utf8.find('\0') == std::string::npos,
            "Invalid SEG-Y reference path.");
    std::filesystem::path path(std::u8string(utf8.begin(), utf8.end()));
    auto ext = path.extension().string();
    for (auto &c : ext) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    require(path.is_absolute() && (ext == ".sgy" || ext == ".segy"),
            "Model references require absolute local .sgy or .segy paths.");
#ifdef _WIN32
    const auto drive = path.root_name().native();
    require(drive.size() == 2 && drive[1] == L':' && path.native().find(L':', 2) == std::wstring::npos,
            "Unsupported SEG-Y drive or network reference.");
#endif
    return path;
}
}
void storeSegyReference(SeisWave::VtsModel::Arrays &a, const Parameters &p, bool shear) {
    if (!p.useImportedMaterial) return;
    require(bool(p.importedMaterial), "Missing external grid.");
    const auto &m = *p.importedMaterial;
    a["ExternalSegyMaterial"] = {2, m.dx, m.dz, m.sourceX0, m.sourceZ0, double(m.sourceDensityInGPerCm3),
                                  double(m.nx), double(m.nz), m.z0};
    const std::string *paths[]{&m.sourceVp, &m.sourceVs, &m.sourceDensity};
    for (int i = 0; i < 3; ++i) {
        if (i == 1 && !shear) continue;
        checkedPath(*paths[i]);
        require(m.sourceSha256[i].size() == 64, "Missing SEG-Y fingerprint. Reimport the original files.");
        auto &entry = a[sourceKeys[i]];
        for (unsigned char c : m.sourceSha256[i]) entry.push_back(c);
        for (unsigned char c : *paths[i]) entry.push_back(c);
    }
}

void restoreSegyReference(const SeisWave::VtsModel::Arrays &a, const std::filesystem::path &model,
                          Parameters &p, bool shear, SegyImportProgress *progress) {
    report(progress, 100);
    if (!a.contains("ExternalSegyMaterial")) {
        for (auto key : sourceKeys) require(!a.contains(key), "Missing SEG-Y reference metadata.");
        return;
    }
    const auto &meta = a.at("ExternalSegyMaterial");
    require(meta.size() == 9 && meta[0] == 2,
            "Legacy external VTS has no source hashes. Reimport the original SEG-Y files.");
    require(meta[5] == 0 || meta[5] == 1, "Invalid source density unit.");
    if (progress) {
        progress->percent.store(0);
        progress->readingVts.store(false);
    }
    const SegyMaterialImportOptions options{meta[1], meta[2], meta[3], meta[4], meta[5] == 1, progress};
    std::array<std::filesystem::path, 3> paths;
    std::array<std::string, 3> hashes;
    for (int i = 0; i < 3; ++i) {
        if (i == 1 && !shear) continue;
        const auto &entry = a.at(sourceKeys[i]);
        require(entry.size() > 64 && entry.size() <= 64 + 32768, "Invalid SEG-Y reference length.");
        std::string bytes;
        for (double v : entry) bytes += static_cast<char>(SeisWave::VtsModel::integer(v, 1, 255));
        hashes[i] = bytes.substr(0, 64);
        paths[i] = checkedPath(bytes.substr(64));
        // A moved experiment may keep its unchanged sources beside the VTS.
        if (!std::filesystem::exists(paths[i])) {
            const auto local = model.parent_path() / paths[i].filename();
            if (std::filesystem::is_regular_file(local)) paths[i] = local;
        }
        if (!std::filesystem::is_regular_file(paths[i]))
            throw std::runtime_error("Missing SEG-Y source: " + fileLabel(paths[i]));
    }
    ImportedMaterialGrid source;
    std::string error;
    if (!readGrid(paths[0], paths[1], paths[2], options, shear, source, error))
        throw std::runtime_error(error);
    for (int i = 0; i < 3; ++i)
        if (source.sourceSha256[i] != hashes[i])
            throw std::runtime_error("SEG-Y SHA-256 mismatch: " + fileLabel(paths[i]));
    require(source.nx == meta[6] && source.nz == meta[7], "SEG-Y source dimensions changed.");
    applyFirstTraceDatum(source);
    require(source.z0 == meta[8], "SEG-Y depth datum mismatch.");
    // Keep the saved target extent, flattening, source and receiver setup, including cropped grids.
    p.importedMaterial = std::make_shared<const ImportedMaterialGrid>(std::move(source));
    p.useImportedMaterial = true;
    validateImportedMaterialExtent(p, shear, progress);
    report(progress, 98);
}
} // namespace Seis2D::Curvilinear

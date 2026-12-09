from pathlib import Path
import math
import struct
import json
import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

# Keep newly generated files outside the source repository. The sibling
# synthetic_1m directory contains curated, versioned input fixtures only.
OUT = Path(__file__).resolve().parents[3].parent / "out" / "model_import" / "synthetic_1m"
OUT.mkdir(parents=True, exist_ok=True)
NX, NZ, DX, DZ = 1001, 601, 1.0, 1.0
X = np.arange(NX, dtype=np.float64) * DX
Z = np.arange(NZ, dtype=np.float64) * DZ

def ibm_float32(value):
    if value == 0 or not math.isfinite(float(value)):
        return 0
    sign = 0x80000000 if value < 0 else 0
    magnitude = abs(float(value))
    exponent = 64
    while magnitude >= 1.0:
        magnitude /= 16.0
        exponent += 1
    while magnitude < 1.0 / 16.0:
        magnitude *= 16.0
        exponent -= 1
    fraction = int(round(magnitude * (1 << 24)))
    if fraction >= (1 << 24):
        fraction >>= 4
        exponent += 1
    if exponent <= 0 or exponent >= 128:
        raise ValueError(f"IBM float exponent out of range: {value}")
    return sign | (exponent << 24) | fraction

def sigmoid(v):
    return 1.0 / (1.0 + np.exp(-np.clip(v, -40.0, 40.0)))

# Smooth, reproducible random surface depth measured downward from the SEG-Y z=0 datum.
# Shorter wavelength modes create several hills and valleys across the 1 km model;
# a filtered noise component adds natural-looking irregularity without stair steps.
rng = np.random.default_rng(20261205)
surface_shape = np.zeros_like(X)
for wavelength in (95.0, 125.0, 165.0, 220.0, 290.0, 360.0):
    amplitude = rng.uniform(0.55, 1.0)
    phase = rng.uniform(0.0, 2.0 * np.pi)
    surface_shape += amplitude * np.sin(2.0 * np.pi * X / wavelength + phase)
noise = rng.normal(0.0, 1.0, NX)
kernel_x = np.arange(-18, 19, dtype=np.float64)
kernel = np.exp(-0.5 * (kernel_x / 6.0) ** 2)
kernel /= kernel.sum()
surface_shape += 0.45 * np.convolve(noise, kernel, mode="same")
surface_shape = (surface_shape - surface_shape.min()) / (surface_shape.max() - surface_shape.min())
surface = 1.0 + 99.0 * surface_shape
zz = Z[:, None]
ss = surface[None, :]

# Deep interfaces are defined on the shared absolute SEG-Y Z axis, so they stay horizontal.
interfaces = (120.0, 240.0, 360.0, 480.0)
vp_levels = (2200.0, 2800.0, 3400.0, 4000.0, 4500.0)
vs_levels = (1100.0, 1500.0, 1900.0, 2300.0, 2600.0)
rho_levels = (2.00, 2.15, 2.30, 2.45, 2.55)
deep_vp = np.full((NZ, NX), vp_levels[0])
deep_vs = np.full((NZ, NX), vs_levels[0])
deep_rho = np.full((NZ, NX), rho_levels[0])
for boundary, left_index in zip(interfaces, range(4)):
    blend = sigmoid((zz - boundary) / 2.5)
    deep_vp += (vp_levels[left_index + 1] - vp_levels[left_index]) * blend
    deep_vs += (vs_levels[left_index + 1] - vs_levels[left_index]) * blend
    deep_rho += (rho_levels[left_index + 1] - rho_levels[left_index]) * blend

# A low-velocity weathering/transition zone follows the smooth free surface and
# merges continuously into the globally horizontal deep-layer model by 16 m,
# keeping the transition above the first deep interface even below the deepest surface.
depth_below_surface = zz - ss
t = np.clip(depth_below_surface / 16.0, 0.0, 1.0)
weathering_weight = t * t * (3.0 - 2.0 * t)
vp = 900.0 + weathering_weight * (deep_vp - 900.0)
vs = 420.0 + weathering_weight * (deep_vs - 420.0)
rho = 1.72 + weathering_weight * (deep_rho - 1.72)
air = zz < ss
for field in (vp, vs, rho):
    field[air] = 0.0

def write_segy(path, field):
    text_header = bytearray(b" " * 3200)
    lines = [
        "C 1 SYNTHETIC THEORETICAL 2D CURVILINEAR TEST MODEL",
        "C 2 IBM FLOAT, ONE TRACE PER X NODE, SAMPLES IN POSITIVE-DOWN Z ORDER",
        "C 3 X=0..1000 M AT 1 M; Z=0..600 M AT 1 M; 1001 TRACES X 601 SAMPLES",
        "C 4 ZERO PREFIX PER TRACE IS AIR MASK; FIRST NONZERO SAMPLE DEFINES SURFACE",
        "C 5 DENSITY IS G/CM3; IMPORT WITH THE DENSITY CONVERSION OPTION ENABLED",
        "C 6 DEEP INTERFACES ARE HORIZONTAL; LOW-VELOCITY WEATHERING ZONE FOLLOWS SURFACE",
    ]
    for i, line in enumerate(lines):
        encoded = line.encode("ascii")[:80].ljust(80, b" ")
        text_header[i * 80:(i + 1) * 80] = encoded
    binary = bytearray(400)
    struct.pack_into(">i", binary, 0, 1)
    struct.pack_into(">h", binary, 16, 1000)  # 1 ms sample interval; physical spacing is set in UI.
    struct.pack_into(">h", binary, 20, NZ)
    struct.pack_into(">h", binary, 24, 1)     # IBM 32-bit float.
    struct.pack_into(">h", binary, 54, 1)     # Meters.
    with path.open("wb") as stream:
        stream.write(text_header)
        stream.write(binary)
        for ix in range(NX):
            header = bytearray(240)
            struct.pack_into(">i", header, 0, ix + 1)
            struct.pack_into(">i", header, 8, 1)
            struct.pack_into(">i", header, 12, ix + 1)
            struct.pack_into(">h", header, 70, 1)  # Coordinate scalar.
            struct.pack_into(">i", header, 72, int(round(X[ix])))
            struct.pack_into(">i", header, 80, int(round(X[ix])))
            struct.pack_into(">h", header, 114, NZ)
            struct.pack_into(">h", header, 116, 1000)
            samples = field[:, ix]
            stream.write(header)
            stream.write(struct.pack(f">{NZ}I", *(ibm_float32(float(v)) for v in samples)))

files = {
    "Vp": "理论模型_纵波速度.sgy",
    "Vs": "理论模型_横波速度.sgy",
    "Density": "理论模型_密度.sgy",
}
for name, field in (("Vp", vp), ("Vs", vs), ("Density", rho)):
    write_segy(OUT / files[name], field)

fig, axes = plt.subplots(3, 1, figsize=(14, 9), sharex=True, layout="constrained")
for ax, (name, field, label, cmap) in zip(axes, (
    ("Vp", vp, "Vp (m/s)", "turbo"),
    ("Vs", vs, "Vs (m/s)", "turbo"),
    ("Density", rho, "Density (g/cm³)", "turbo"),
)):
    shown = np.ma.masked_where(field <= 0, field)
    image = ax.imshow(shown, origin="upper", extent=(0, 1000, 600, 0), aspect="auto", cmap=cmap)
    ax.plot(X, surface, color="black", linewidth=0.8)
    ax.set_ylabel("Depth (m)")
    ax.set_title(name)
    fig.colorbar(image, ax=ax, label=label, pad=0.01)
axes[-1].set_xlabel("X (m)")
fig.suptitle("Synthetic SEG-Y test model: smooth free surface, air mask, low-velocity cap, horizontal deep layers")
fig.savefig(OUT / "理论模型预览.png", dpi=180)
plt.close(fig)

metadata = {
    "dimensions_nodes": [NX, NZ],
    "extent_m": {"x": [0, 1000], "z": [0, 600]},
    "sampling_m": {"dx": DX, "dz": DZ},
    "trace_count": NX,
    "samples_per_trace": NZ,
    "sample_format": "SEG-Y format code 1, IBM float32",
    "density_unit_in_file": "g/cm^3",
    "air_mask": "zero-valued samples above first valid sample on each trace",
    "surface_depth_range_m": [float(surface.min()), float(surface.max())],
    "surface_profile": {
        "type": "smooth deterministic random relief",
        "random_seed": 20261205,
        "sinusoid_wavelengths_m": [95, 125, 165, 220, 290, 360],
    },
    "deep_horizontal_interfaces_m": list(interfaces),
    "files": files,
}
(OUT / "模型说明.json").write_text(json.dumps(metadata, ensure_ascii=False, indent=2), encoding="utf-8")
print(json.dumps(metadata, ensure_ascii=False, indent=2))

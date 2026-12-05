from pathlib import Path
import json, os

OUT = Path(__file__).resolve().parents[2] / "out"
Q_GROUPS = ("jingbian-q-5km", "qp-qs-2d", "loess-apparent-attenuation")

def configured_root(key, env):
    value = os.environ.get(env)
    config = OUT / "jingbian_data_location.json"
    if not value and config.is_file():
        value = json.loads(config.read_text(encoding="utf-8-sig")).get(key)
    if not value:
        return None
    root = Path(value).expanduser()
    if not root.is_absolute() or not root.is_dir():
        raise ValueError(f"Configured data root must be an existing absolute directory: {root}")
    return root.resolve()

def allowed_q_output(path):
    path = Path(path).resolve()
    local = OUT.resolve()
    if path != local and path.is_relative_to(local):
        return True
    q = configured_root("q_root", "SEISWAVE_Q_ROOT")
    return q is not None and any(path.is_relative_to((q / group).resolve()) for group in Q_GROUPS)

def provenance_path(path):
    path = Path(path).resolve()
    workspace = OUT.parent.resolve()
    if path.is_relative_to(workspace):
        return str(path.relative_to(workspace))
    q = configured_root("q_root", "SEISWAVE_Q_ROOT")
    if q is not None and path.is_relative_to(q):
        return "q_data/" + path.relative_to(q).as_posix()
    return str(path)

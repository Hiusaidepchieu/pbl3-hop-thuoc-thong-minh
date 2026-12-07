"""
Server nhan dien va dang ky khuon mat cho he thong cap thuoc ESP32-S3.
Chay:  py -3.12 face_server.py
Thu muc:  known/  (anh dang ky: <id>_1.jpg, <id>_2.jpg ...)
          debug/  (anh ESP32 gui len de kiem tra)
          patients.json (danh sach benh nhan + ngan servo 1..3)
"""
import os
import io
import json
import time
import numpy as np
import face_recognition
from flask import Flask, request, jsonify, make_response
from PIL import Image, ImageOps

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
KNOWN_DIR = os.path.join(BASE_DIR, "known")
DEBUG_DIR = os.path.join(BASE_DIR, "debug")
PATIENTS_FILE = os.path.join(BASE_DIR, "patients.json")

TOLERANCE = 0.45        # cang nho cang chat (mac dinh thu vien la 0.6)
TOKEN = "9df052e60cc69c5a1e64e27f"
MAX_SIDE = 800          # thu nho anh de nhan dien nhanh hon

os.makedirs(KNOWN_DIR, exist_ok=True)
os.makedirs(DEBUG_DIR, exist_ok=True)

DEFAULT_PATIENTS = {
    "bn1": {"name": "Bệnh nhân 1", "tray": 1, "medicine": "", "color": "4f46e5"},
    "bn2": {"name": "Bệnh nhân 2", "tray": 2, "medicine": "", "color": "0ea5e9"},
    "bn3": {"name": "Bệnh nhân 3", "tray": 3, "medicine": "", "color": "10b981"},
}

app = Flask(__name__)
known_enc, known_names = [], []


def load_patients():
    if not os.path.exists(PATIENTS_FILE):
        save_patients(DEFAULT_PATIENTS)
        return dict(DEFAULT_PATIENTS)
    try:
        with open(PATIENTS_FILE, "r", encoding="utf-8") as fh:
            data = json.load(fh)
            if isinstance(data, dict):
                return data
    except Exception as e:
        print("Loi doc patients.json:", e)
    return dict(DEFAULT_PATIENTS)


def save_patients(data):
    with open(PATIENTS_FILE, "w", encoding="utf-8") as fh:
        json.dump(data, fh, ensure_ascii=False, indent=2)


def to_array(img: Image.Image) -> np.ndarray:
    img = ImageOps.exif_transpose(img).convert("RGB")
    img.thumbnail((MAX_SIDE, MAX_SIDE))
    return np.array(img)


def get_image_counts():
    counts = {}
    for f in os.listdir(KNOWN_DIR):
        if not f.lower().endswith((".jpg", ".jpeg", ".png")):
            continue
        pid = f.rsplit(".", 1)[0].split("_")[0].lower()
        counts[pid] = counts.get(pid, 0) + 1
    return counts


def load_known():
    known_enc.clear()
    known_names.clear()
    for f in sorted(os.listdir(KNOWN_DIR)):
        if not f.lower().endswith((".jpg", ".jpeg", ".png")):
            continue
        try:
            arr = to_array(Image.open(os.path.join(KNOWN_DIR, f)))
            encs = face_recognition.face_encodings(arr)
            if len(encs) == 1:
                known_enc.append(encs[0])
                known_names.append(f.rsplit(".", 1)[0].split("_")[0].lower())
                print(f"  [OK]   {f}")
            else:
                print(f"  [BO QUA] {f}: tim thay {len(encs)} khuon mat (can dung 1)")
        except Exception as e:
            print(f"  [LOI]  {f}: {e}")
    print(f"Da nap {len(known_enc)} anh cua {len(set(known_names))} nguoi.\n")


@app.after_request
def add_cors_headers(resp):
    resp.headers["Access-Control-Allow-Origin"] = "*"
    resp.headers["Access-Control-Allow-Methods"] = "GET, POST, OPTIONS"
    resp.headers["Access-Control-Allow-Headers"] = "Content-Type, X-Token, ngrok-skip-browser-warning"
    return resp


@app.route("/health", methods=["GET", "OPTIONS"])
def health():
    if request.method == "OPTIONS":
        return make_response("", 204)
    return "OK"


@app.route("/patients", methods=["GET", "OPTIONS"])
def list_patients():
    if request.method == "OPTIONS":
        return make_response("", 204)
    return jsonify({
        "ok": True,
        "patients": load_patients(),
        "counts": get_image_counts(),
    })


@app.route("/patients/save", methods=["POST", "OPTIONS"])
def api_save_patient():
    if request.method == "OPTIONS":
        return make_response("", 204)
    body = request.get_json(silent=True) or {}
    patients = load_patients()

    pid = str(body.get("id", "")).strip().lower()
    if not pid:
        # Tu sinh id bn4, bn5, ...
        idx = len(patients) + 1
        while f"bn{idx}" in patients:
            idx += 1
        pid = f"bn{idx}"
    else:
        # Chi giu ky tu an toan cho ten file
        pid = "".join(ch for ch in pid if ch.isalnum())

    if not pid:
        return jsonify({"ok": False, "error": "ID khong hop le"}), 400

    tray = int(body.get("tray", 1))
    if tray not in (1, 2, 3):
        tray = 1

    name = str(body.get("name", "")).strip() or f"Bệnh nhân {len(patients) + 1}"
    medicine = str(body.get("medicine", "")).strip()
    color = str(body.get("color", "")).strip() or "6366f1"

    patients[pid] = {
        "name": name,
        "tray": tray,
        "medicine": medicine,
        "color": color,
    }
    save_patients(patients)
    return jsonify({"ok": True, "id": pid, "patient": patients[pid], "patients": patients})


@app.route("/patients/delete", methods=["POST", "OPTIONS"])
def api_delete_patient():
    if request.method == "OPTIONS":
        return make_response("", 204)
    body = request.get_json(silent=True) or {}
    pid = str(body.get("id", "")).strip().lower()
    if not pid:
        return jsonify({"ok": False, "error": "Thieu id"}), 400

    patients = load_patients()
    patients.pop(pid, None)
    save_patients(patients)

    removed = 0
    for f in os.listdir(KNOWN_DIR):
        if f.lower().startswith(pid + "_") and f.lower().endswith((".jpg", ".jpeg", ".png")):
            os.remove(os.path.join(KNOWN_DIR, f))
            removed += 1

    load_known()
    return jsonify({"ok": True, "removed_images": removed, "patients": patients})


@app.route("/register", methods=["POST", "OPTIONS"])
def register():
    if request.method == "OPTIONS":
        return make_response("", 204)

    pid = (request.form.get("person") or request.args.get("person") or "").strip().lower()
    pid = "".join(ch for ch in pid if ch.isalnum())
    if not pid:
        return jsonify({"ok": False, "error": "Thiếu mã bệnh nhân"}), 400

    if "image" in request.files:
        raw = request.files["image"].read()
    else:
        raw = request.get_data()

    if not raw:
        return jsonify({"ok": False, "error": "Không có dữ liệu ảnh"}), 400

    try:
        img = Image.open(io.BytesIO(raw))
        arr = to_array(img)
    except Exception as e:
        return jsonify({"ok": False, "error": f"Ảnh không hợp lệ: {e}"}), 400

    encs = face_recognition.face_encodings(arr)
    if len(encs) == 0:
        return jsonify({"ok": False, "error": "Không tìm thấy khuôn mặt trong ảnh! Hãy chụp rõ mặt hơn."}), 400
    if len(encs) > 1:
        return jsonify({"ok": False, "error": f"Phát hiện {len(encs)} khuôn mặt! Chỉ để 1 người trong khung hình."}), 400

    # Tim so thu tu tiep theo cho <pid>_N.jpg
    max_idx = 0
    for f in os.listdir(KNOWN_DIR):
        base, ext = os.path.splitext(f)
        if ext.lower() not in (".jpg", ".jpeg", ".png"):
            continue
        parts = base.split("_")
        if len(parts) >= 2 and parts[0].lower() == pid and parts[1].isdigit():
            max_idx = max(max_idx, int(parts[1]))

    filename = f"{pid}_{max_idx + 1}.jpg"
    save_path = os.path.join(KNOWN_DIR, filename)
    ImageOps.exif_transpose(img).convert("RGB").save(save_path, "JPEG", quality=92)

    # Cap nhat thong tin benh nhan neu co gui kem
    patients = load_patients()
    if pid not in patients or request.form.get("name") or request.form.get("tray"):
        tray = int(request.form.get("tray") or patients.get(pid, {}).get("tray") or 1)
        if tray not in (1, 2, 3):
            tray = 1
        patients[pid] = {
            "name": (request.form.get("name") or patients.get(pid, {}).get("name") or pid).strip(),
            "tray": tray,
            "medicine": (request.form.get("medicine") or patients.get(pid, {}).get("medicine") or "").strip(),
            "color": (request.form.get("color") or patients.get(pid, {}).get("color") or "6366f1").strip(),
        }
        save_patients(patients)

    load_known()
    counts = get_image_counts()
    print(f"[DANG KY] Da luu {filename} (tong {counts.get(pid, 0)} anh)")
    return jsonify({
        "ok": True,
        "id": pid,
        "file": filename,
        "count": counts.get(pid, 0),
        "patients": patients,
        "counts": counts,
    })


@app.route("/recognize", methods=["POST"])
def recognize():
    if TOKEN and request.headers.get("X-Token") != TOKEN:
        print("Tu choi: sai token")
        return "FAIL"

    stamp = time.strftime("%Y%m%d_%H%M%S")
    try:
        raw = request.get_data()
        img = Image.open(io.BytesIO(raw))
        img = img.rotate(-90, expand=True)   # Xoay 90 do theo chieu kim dong ho cho cam nam ngang
        img.convert("RGB").save(os.path.join(DEBUG_DIR, f"{stamp}.jpg"), "JPEG", quality=92)
        arr = to_array(img)
    except Exception as e:
        print("Loi doc anh:", e)
        return "FAIL"

    encs = face_recognition.face_encodings(arr)
    if len(encs) != 1:
        print(f"[{stamp}] Tu choi: tim thay {len(encs)} khuon mat (can dung 1)")
        return "FAIL"
    if not known_enc:
        print(f"[{stamp}] Chua co anh dang ky trong thu muc known/")
        return "FAIL"

    dists = face_recognition.face_distance(known_enc, encs[0])
    i = int(np.argmin(dists))
    best = float(dists[i])
    if best <= TOLERANCE:
        pid = known_names[i]
        patients = load_patients()
        tray = patients.get(pid, {}).get("tray", 0)
        print(f"[{stamp}] OK: {pid} -> khay {tray} (khoang cach {best:.3f})")
        if tray in (1, 2, 3):
            return f"OK:{pid}:{tray}"
        return f"OK:{pid}"

    print(f"[{stamp}] Tu choi: nguoi gan nhat {known_names[i]} cach {best:.3f} > {TOLERANCE}")
    return "FAIL"


if __name__ == "__main__":
    print("Dang nap anh dang ky...")
    load_patients()
    load_known()
    app.run(host="0.0.0.0", port=5000)

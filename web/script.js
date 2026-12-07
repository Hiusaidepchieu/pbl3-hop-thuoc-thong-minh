// =====================================================
// Dashboard cap thuoc (ban v5) - Firebase Realtime Database
// ESP32 (smart_lock_v5) ghi:
//   /sensor_data/timestamp, detected     - gio + cam bien
//   /medicine/tray1..3                   - trang thai khay (OPEN/CLOSE)
//   /history/<key>  {name,result,tray,time}  - MOI LAN QUET MAT / BAO THUC
// Web ghi:
//   /control/servo1..3                   - nut Mo/Dong
//   /alarms  "HH:MM,khay;HH:MM,khay"     - lich hen (khay = all|1|2|3), ESP32 doc va keu coi
// =====================================================

const firebaseConfig = {
  apiKey: "AIzaSyD5J0CoTmQJqFaezgT7nfF2uAn3GA-LemU",
  authDomain: "pbl3-b2afb.firebaseapp.com",
  databaseURL: "https://pbl3-b2afb-default-rtdb.firebaseio.com",
  projectId: "pbl3-b2afb",
  storageBucket: "pbl3-b2afb.firebasestorage.app",
  messagingSenderId: "640943435731",
  appId: "1:640943435731:web:d31ce95acef3f24db88926"
};
firebase.initializeApp(firebaseConfig);
const db = firebase.database();
const auth = firebase.auth();

const DEFAULT_PATIENTS = {
  bn1: { name: "Bệnh nhân 1", tray: 1, medicine: "", color: "4f46e5" },
  bn2: { name: "Bệnh nhân 2", tray: 2, medicine: "", color: "0ea5e9" },
  bn3: { name: "Bệnh nhân 3", tray: 3, medicine: "", color: "10b981" }
};
const PALETTE = ["4f46e5", "0ea5e9", "10b981", "f59e0b", "ec4899", "8b5cf6", "14b8a6"];

let PERSON_INFO = Object.assign({}, DEFAULT_PATIENTS);
let IMAGE_COUNTS = {};
let esp32CaptureUrl = "";

const OFFLINE_AFTER_MS = 20000;
const MAX_ALARMS = 10;

// ---------------- Trang thai ----------------
let fbConnected = false;
let deviceOnline = false;
let lastTs = null;
let lastTsChange = 0;
let deviceTs = "";           // timestamp moi nhat tu ESP32
let history = [];            // [{key,name,result,tray,time}] tang dan theo thoi gian
let historyReady = false;
let lastHistoryKey = null;
let alarmRaw = "";

const $ = (id) => document.getElementById(id);

// ---------------- Tien ich ----------------
function parseTs(s) {
  const m = /^(\d{4})-(\d{2})-(\d{2}) (\d{2}):(\d{2}):(\d{2})$/.exec(s || "");
  if (!m) return null;
  return new Date(+m[1], +m[2] - 1, +m[3], +m[4], +m[5], +m[6]);
}
function fmtFull(s) {
  const m = /^(\d{4})-(\d{2})-(\d{2}) (\d{2}):(\d{2}):(\d{2})$/.exec(s || "");
  return m ? `${m[4]}:${m[5]}:${m[6]}  ·  ${m[3]}/${m[2]}/${m[1]}` : "--:--:--";
}
function fmtShort(s) {
  const m = /^(\d{4})-(\d{2})-(\d{2}) (\d{2}):(\d{2}):(\d{2})$/.exec(s || "");
  return m ? `${m[4]}:${m[5]} · ${m[3]}/${m[2]}` : "—";
}
function avatarUrl(name, color) {
  return "https://ui-avatars.com/api/?name=" + encodeURIComponent(name) +
         "&background=" + color + "&color=fff&size=160&bold=true";
}
function todayStr() {
  if (deviceTs) return deviceTs.slice(0, 10);
  const d = new Date(), p = (n) => String(n).padStart(2, "0");
  return `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())}`;
}

// Chuan hoa 1 dong lich su thanh thong tin hien thi
function describe(h) {
  const key = String(h.name || "").toLowerCase();
  const info = PERSON_INFO[key];
  if (h.result === "OK") {
    return {
      title: info ? info.name : (h.name || "?"),
      avatar: avatarUrl(info ? info.name : (h.name || "?"), info ? info.color : "0D8ABC"),
      badge: "Đã mở Ngăn " + h.tray, cls: "ok", icon: "fa-door-open"
    };
  }
  if (h.result === "UNASSIGNED") {
    return {
      title: info ? info.name : (h.name || "?"),
      avatar: avatarUrl(info ? info.name : (h.name || "?"), "f59e0b"),
      badge: "Chưa gán ngăn", cls: "warn", icon: "fa-circle-question"
    };
  }
  if (h.result === "ALARM") {
    return {
      title: "Báo thức uống thuốc",
      avatar: avatarUrl("⏰", "6366f1"),
      badge: Number(h.tray) === 0 ? "Tất cả các ngăn" : "Ngăn " + h.tray,
      cls: "info", icon: "fa-bell"
    };
  }
  return {
    title: "Người lạ / không nhận ra",
    avatar: avatarUrl("?", "ef4444"),
    badge: "Từ chối", cls: "bad", icon: "fa-ban"
  };
}

// ---------------- Toast ----------------
function toast(title, text, cls) {
  const box = $("toast-box");
  const el = document.createElement("div");
  el.className = "toast-item " + (cls || "ok");
  const t = document.createElement("div"); t.className = "toast-title"; t.textContent = title;
  const p = document.createElement("div"); p.className = "toast-text"; p.textContent = text;
  el.appendChild(t); el.appendChild(p);
  box.appendChild(el);
  requestAnimationFrame(() => el.classList.add("show"));
  setTimeout(() => {
    el.classList.remove("show");
    setTimeout(() => el.remove(), 400);
  }, 6000);
}

// ---------------- Ket noi ----------------
function renderConnection() {
  const el = $("connection-status");
  let text, cls;
  if (!fbConnected)        { text = "Mất kết nối Firebase"; cls = "bad"; }
  else if (!deviceOnline)  { text = "ESP32 ngoại tuyến";    cls = "warn"; }
  else                     { text = "Thiết bị đang hoạt động"; cls = "ok"; }
  el.className = "status-pill " + cls;
  $("connection-text").textContent = text;
}

db.ref(".info/connected").on("value", (snap) => {
  fbConnected = snap.val() === true;
  renderConnection();
});

setInterval(() => {
  if (lastTsChange) {
    const online = Date.now() - lastTsChange < OFFLINE_AFTER_MS;
    if (online !== deviceOnline) { deviceOnline = online; renderConnection(); }
  }
}, 3000);

// ---------------- Cam bien + gio ----------------
db.ref("sensor_data").on("value", (snap) => {
  const s = snap.val() || {};
  deviceTs = s.timestamp || deviceTs;
  $("rtc-time").textContent = fmtFull(s.timestamp);

  const pir = $("pir-status");
  if (s.detected === true) { pir.textContent = "Có người đang lấy thuốc"; pir.className = "sensor on"; }
  else                     { pir.textContent = "Chưa có người lấy thuốc";  pir.className = "sensor"; }

  if (s.timestamp !== lastTs) {
    lastTs = s.timestamp;
    lastTsChange = Date.now();
    if (!deviceOnline) { deviceOnline = true; renderConnection(); }
  }
  renderStats();
});

// ---------------- Khay thuoc ----------------
db.ref("medicine").on("value", (snap) => {
  const m = snap.val() || {};
  for (let i = 1; i <= 3; i++) {
    const open = String(m["tray" + i] || "CLOSE").toUpperCase() === "OPEN";
    const st = $("tray-state-" + i);
    st.textContent = open ? "ĐANG MỞ" : "ĐANG ĐÓNG";
    st.className = "tray-state " + (open ? "open" : "closed");
  }
});

function controlServo(n, state) {
  const st = $("tray-state-" + n);
  if (st) {
    const open = (state === "OPEN");
    st.textContent = open ? "ĐANG MỞ..." : "ĐANG ĐÓNG...";
    st.className = "tray-state " + (open ? "open" : "closed");
  }
  db.ref("control/servo" + n).set(state).catch((e) => alert("Gửi lệnh thất bại: " + e.message));
}

// ---------------- Lich su quet ----------------
db.ref("history").limitToLast(60).on("value", (snap) => {
  const val = snap.val() || {};
  history = Object.keys(val).sort().map((k) => Object.assign({ key: k }, val[k]));

  const newest = history.length ? history[history.length - 1] : null;
  if (historyReady && newest && newest.key !== lastHistoryKey) {
    const d = describe(newest);
    if (newest.result === "OK")          toast("Xin chào " + d.title, "Đã mở Ngăn " + newest.tray + " · " + fmtShort(newest.time), "ok");
    else if (newest.result === "ALARM")  toast("Đến giờ uống thuốc", d.badge + " · " + fmtShort(newest.time), "info");
    else if (newest.result === "UNASSIGNED") toast(d.title, "Nhận ra khuôn mặt nhưng chưa gán ngăn", "warn");
    else                                 toast("Không nhận ra khuôn mặt", fmtShort(newest.time), "bad");
  }
  lastHistoryKey = newest ? newest.key : null;
  historyReady = true;

  renderHero();
  renderPeople();
  renderHistory();
  renderStats();
});

function renderHero() {
  const faceEntries = history.filter((h) => h.result !== "ALARM");
  const h = faceEntries.length ? faceEntries[faceEntries.length - 1] : null;
  const avatar = $("hero-avatar"), name = $("hero-name"), badge = $("hero-badge");
  const time = $("hero-time"), tray = $("hero-tray");

  if (!h) {
    avatar.src = avatarUrl("?", "94a3b8");
    name.textContent = "Chưa có lượt quét nào";
    badge.className = "pill gray"; badge.innerHTML = '<i class="fas fa-hourglass-half"></i> Đang chờ';
    time.textContent = "—"; tray.textContent = "—";
    return;
  }
  const d = describe(h);
  avatar.src = d.avatar;
  name.textContent = d.title;
  badge.className = "pill " + d.cls;
  badge.innerHTML = '<i class="fas ' + d.icon + '"></i> ' + d.badge;
  time.textContent = fmtFull(h.time);
  tray.textContent = h.result === "OK" ? "Ngăn " + h.tray : "—";
}

function renderPeople() {
  const wrap = $("people");
  wrap.innerHTML = "";
  const today = todayStr();
  const now = parseTs(deviceTs);

  Object.keys(PERSON_INFO).forEach((key) => {
    const info = PERSON_INFO[key];
    const mine = history.filter((h) => h.result === "OK" && String(h.name).toLowerCase() === key);
    const last = mine.length ? mine[mine.length - 1] : null;
    const todayCount = mine.filter((h) => String(h.time).startsWith(today)).length;

    let live = false;
    if (last && now) {
      const t = parseTs(last.time);
      live = t && Math.abs(now - t) <= 20000;
    }

    const card = document.createElement("div");
    card.className = "person-card" + (live ? " live" : "");
    card.style.cursor = "pointer";
    card.title = "Bấm để sửa ngăn thuốc hoặc thêm ảnh khuôn mặt";
    card.onclick = () => selectPatientForEdit(key);

    const img = document.createElement("img");
    img.src = avatarUrl(info.name, info.color || "6366f1");
    img.alt = info.name;

    const nm = document.createElement("div"); nm.className = "person-name"; nm.textContent = info.name;
    const chip = document.createElement("div"); chip.className = "person-chip";
    chip.textContent = "Ngăn " + info.tray + " · Servo " + info.tray;
    const medEl = document.createElement("div"); medEl.className = "person-meta";
    const imgCnt = IMAGE_COUNTS[key];
    const medParts = [];
    if (info.medicine) medParts.push("Thuốc: " + info.medicine);
    if (imgCnt !== undefined) medParts.push(imgCnt + " ảnh");
    medEl.textContent = medParts.join(" · ") || "—";
    const lastEl = document.createElement("div"); lastEl.className = "person-meta";
    lastEl.textContent = last ? "Gần nhất: " + fmtShort(last.time) : "Chưa quét lần nào";
    const cnt = document.createElement("div"); cnt.className = "person-count";
    cnt.textContent = todayCount + " lượt hôm nay";

    card.appendChild(img); card.appendChild(nm); card.appendChild(chip);
    card.appendChild(medEl); card.appendChild(lastEl); card.appendChild(cnt);
    wrap.appendChild(card);
  });
}

function renderHistory() {
  const box = $("history");
  box.innerHTML = "";
  if (history.length === 0) {
    const e = document.createElement("div");
    e.className = "empty"; e.textContent = "Chưa có lượt quét nào. Hãy bấm nút trên thiết bị để quét khuôn mặt.";
    box.appendChild(e);
    return;
  }
  history.slice().reverse().forEach((h) => {
    const d = describe(h);
    const row = document.createElement("div");
    row.className = "hist-item";

    const img = document.createElement("img"); img.src = d.avatar; img.alt = "";
    const mid = document.createElement("div"); mid.className = "hist-mid";
    const t = document.createElement("div"); t.className = "hist-name"; t.textContent = d.title;
    const s = document.createElement("div"); s.className = "hist-time"; s.textContent = fmtFull(h.time);
    mid.appendChild(t); mid.appendChild(s);

    const b = document.createElement("span");
    b.className = "pill " + d.cls;
    b.innerHTML = '<i class="fas ' + d.icon + '"></i> ';
    b.appendChild(document.createTextNode(d.badge));

    row.appendChild(img); row.appendChild(mid); row.appendChild(b);
    box.appendChild(row);
  });
}

function renderStats() {
  const today = todayStr();
  const todays = history.filter((h) => h.result !== "ALARM" && String(h.time).startsWith(today));
  $("stat-total").textContent  = todays.length;
  $("stat-ok").textContent     = todays.filter((h) => h.result === "OK").length;
  $("stat-denied").textContent = todays.filter((h) => h.result !== "OK").length;
}

// ---------------- Hen gio ----------------
function parseAlarms(str) {
  return String(str || "").split(";").filter(Boolean).map((x) => {
    const p = x.split(",");
    return { time: p[0], tray: p[1] || "all" };
  });
}
function serializeAlarms(list) {
  list.sort((a, b) => a.time.localeCompare(b.time));
  return list.map((a) => a.time + "," + a.tray).join(";");
}

db.ref("alarms").on("value", (snap) => {
  alarmRaw = snap.val() || "";
  renderAlarms();
});

function renderAlarms() {
  const box = $("alarm-list");
  box.innerHTML = "";
  const list = parseAlarms(alarmRaw).sort((a, b) => a.time.localeCompare(b.time));
  if (list.length === 0) {
    const e = document.createElement("div"); e.className = "empty"; e.textContent = "Chưa có lịch hẹn nào.";
    box.appendChild(e);
    return;
  }
  list.forEach((a) => {
    const chip = document.createElement("div"); chip.className = "alarm-chip";
    const t = document.createElement("span"); t.className = "alarm-time"; t.textContent = a.time;
    const tr = document.createElement("span"); tr.className = "alarm-tray";
    tr.textContent = a.tray === "all" ? "Tất cả các ngăn" : "Ngăn " + a.tray;
    const del = document.createElement("button"); del.className = "alarm-del"; del.title = "Xóa";
    del.innerHTML = '<i class="fas fa-xmark"></i>';
    del.onclick = () => deleteAlarm(a.time, a.tray);
    chip.appendChild(t); chip.appendChild(tr); chip.appendChild(del);
    box.appendChild(chip);
  });
}

function setAlarm() {
  const time = $("alarm-time").value;
  const tray = $("alarm-compartment").value;
  if (!time) { alert("Vui lòng chọn giờ."); return; }
  db.ref("alarms").transaction((cur) => {
    const list = parseAlarms(cur);
    if (list.some((a) => a.time === time && a.tray === tray)) return cur;   // da co
    if (list.length >= MAX_ALARMS) return;                                  // huy
    list.push({ time: time, tray: tray });
    return serializeAlarms(list);
  }, (err, committed) => {
    if (err) alert("Lưu lịch thất bại: " + err.message);
    else if (!committed) alert("Không thể thêm (đã đủ " + MAX_ALARMS + " lịch).");
    else { $("alarm-time").value = ""; toast("Đã đặt lịch", time + " · " + (tray === "all" ? "tất cả ngăn" : "Ngăn " + tray), "info"); }
  });
}

function deleteAlarm(time, tray) {
  db.ref("alarms").transaction((cur) => {
    const list = parseAlarms(cur).filter((a) => !(a.time === time && a.tray === tray));
    return list.length ? serializeAlarms(list) : null;
  });
}

// ============================================================
// QUAN LY BENH NHAN & DANG KY KHUON MAT
// ============================================================
let regBlob = null;
let webcamStream = null;

function serverBaseUrl() {
  const el = $("face-server-url");
  const u = (el ? el.value : "http://172.20.10.9:5000").trim().replace(/\/+$/, "");
  if (el) localStorage.setItem("faceServerUrl", u);
  return u;
}

function setRegStatus(msg, isErr) {
  const el = $("reg-status");
  if (!el) return;
  el.textContent = msg;
  el.className = "small mt-2 " + (isErr ? "text-danger fw-semibold" : "text-success fw-semibold");
}

function renderPatientSelect() {
  const sel = $("reg-select");
  if (!sel) return;
  const cur = sel.value || "__new__";
  sel.innerHTML = '<option value="__new__">+ Thêm bệnh nhân mới</option>';
  Object.keys(PERSON_INFO).forEach((k) => {
    const p = PERSON_INFO[k];
    const opt = document.createElement("option");
    opt.value = k;
    const cnt = IMAGE_COUNTS[k] !== undefined ? ` (${IMAGE_COUNTS[k]} ảnh)` : "";
    opt.textContent = `${p.name} — Ngăn ${p.tray}${cnt}`;
    sel.appendChild(opt);
  });
  if ([...sel.options].some((o) => o.value === cur)) sel.value = cur;
  onSelectPatientChange();
}

function nextPatientDefaults() {
  const n = Object.keys(PERSON_INFO).length + 1;
  return { name: "Bệnh nhân " + n, tray: 1, medicine: "" };
}

function onSelectPatientChange() {
  const sel = $("reg-select");
  if (!sel) return;
  const val = sel.value;
  const delBtn = $("btn-del-patient");
  if (val === "__new__") {
    const d = nextPatientDefaults();
    $("reg-name").value = d.name;
    $("reg-tray").value = String(d.tray);
    $("reg-medicine").value = "";
    if (delBtn) delBtn.style.display = "none";
  } else {
    const p = PERSON_INFO[val] || {};
    $("reg-name").value = p.name || val;
    $("reg-tray").value = String(p.tray || 1);
    $("reg-medicine").value = p.medicine || "";
    if (delBtn) delBtn.style.display = "inline-block";
  }
}

function selectPatientForEdit(id) {
  const sel = $("reg-select");
  if (!sel) return;
  sel.value = id;
  onSelectPatientChange();
  sel.scrollIntoView({ behavior: "smooth", block: "center" });
}

db.ref("camera/image_url").on("value", (snap) => {
  esp32CaptureUrl = snap.val() || "";
});

db.ref("patients").on("value", (snap) => {
  const val = snap.val();
  if (val && typeof val === "object" && Object.keys(val).length > 0) {
    PERSON_INFO = val;
  } else {
    PERSON_INFO = Object.assign({}, DEFAULT_PATIENTS);
    db.ref("patients").set(DEFAULT_PATIENTS);
  }
  renderPatientSelect();
  renderPeople();
  renderHero();
  renderHistory();
});

async function syncFromServer() {
  try {
    const res = await fetch(serverBaseUrl() + "/patients", {
      headers: { "ngrok-skip-browser-warning": "true" }
    });
    const data = await res.json();
    if (data.ok) {
      IMAGE_COUNTS = data.counts || {};
      if (data.patients && Object.keys(data.patients).length > 0) {
        PERSON_INFO = data.patients;
        await db.ref("patients").set(PERSON_INFO);
      }
      renderPatientSelect();
      renderPeople();
      setRegStatus("Đã đồng bộ với server nhận diện.", false);
    }
  } catch (e) {
    setRegStatus("Không kết nối được server (" + e.message + "). Hãy kiểm tra face_server.py đang chạy.", true);
  }
}

function genNewId() {
  let idx = 1;
  while (PERSON_INFO["bn" + idx]) idx++;
  return "bn" + idx;
}

async function savePatientInfo() {
  const selVal = $("reg-select").value;
  const id = (selVal === "__new__") ? genNewId() : selVal;
  const name = $("reg-name").value.trim() || ("Bệnh nhân " + (Object.keys(PERSON_INFO).length + 1));
  const tray = Number($("reg-tray").value) || 1;
  const medicine = $("reg-medicine").value.trim();
  const color = (PERSON_INFO[id] && PERSON_INFO[id].color) || PALETTE[Object.keys(PERSON_INFO).length % PALETTE.length];

  const payload = { id, name, tray, medicine, color };
  try {
    const res = await fetch(serverBaseUrl() + "/patients/save", {
      method: "POST",
      headers: { "Content-Type": "application/json", "ngrok-skip-browser-warning": "true" },
      body: JSON.stringify(payload)
    });
    const data = await res.json();
    if (!data.ok) throw new Error(data.error || "Lỗi server");
    PERSON_INFO[id] = data.patient;
    await db.ref("patients/" + id).set(data.patient);
    renderPatientSelect();
    $("reg-select").value = id;
    onSelectPatientChange();
    renderPeople();
    setRegStatus(`Đã lưu ${name} → Ngăn ${tray} (Servo ${tray}).`, false);
    toast("Đã lưu bệnh nhân", `${name} · Ngăn ${tray}`, "ok");
  } catch (e) {
    setRegStatus("Lưu thất bại: " + e.message, true);
  }
}

async function deleteSelectedPatient() {
  const id = $("reg-select").value;
  if (!id || id === "__new__") return;
  const p = PERSON_INFO[id];
  if (!confirm(`Xóa "${p ? p.name : id}" và toàn bộ ảnh khuôn mặt của người này?`)) return;
  try {
    const res = await fetch(serverBaseUrl() + "/patients/delete", {
      method: "POST",
      headers: { "Content-Type": "application/json", "ngrok-skip-browser-warning": "true" },
      body: JSON.stringify({ id })
    });
    const data = await res.json();
    if (!data.ok) throw new Error(data.error || "Lỗi xóa");
    delete PERSON_INFO[id];
    delete IMAGE_COUNTS[id];
    await db.ref("patients/" + id).remove();
    $("reg-select").value = "__new__";
    renderPatientSelect();
    renderPeople();
    setRegStatus("Đã xóa bệnh nhân và ảnh liên quan.", false);
  } catch (e) {
    setRegStatus("Xóa thất bại: " + e.message, true);
  }
}

function showPreviewBlob(blob) {
  regBlob = blob;
  stopWebcam();
  const img = $("reg-preview");
  img.src = URL.createObjectURL(blob);
  img.style.display = "block";
  $("reg-placeholder").style.display = "none";
}

function stopWebcam() {
  if (webcamStream) {
    webcamStream.getTracks().forEach((t) => t.stop());
    webcamStream = null;
  }
  const v = $("reg-video");
  if (v) v.style.display = "none";
  const btn = $("btn-webcam");
  if (btn) btn.innerHTML = '<i class="fas fa-video me-1"></i> Bật Webcam';
}

async function toggleWebcam() {
  const v = $("reg-video");
  const btn = $("btn-webcam");
  if (!webcamStream) {
    try {
      webcamStream = await navigator.mediaDevices.getUserMedia({ video: true });
      v.srcObject = webcamStream;
      v.style.display = "block";
      $("reg-preview").style.display = "none";
      $("reg-placeholder").style.display = "none";
      btn.innerHTML = '<i class="fas fa-camera me-1"></i> Chụp Webcam';
      setRegStatus("Đang mở webcam — bấm 'Chụp Webcam' để lấy ảnh.", false);
    } catch (e) {
      setRegStatus("Không mở được webcam (cần mở web qua http://localhost/... hoặc dùng nút 'Chụp từ ESP32' / 'Chọn ảnh').", true);
    }
  } else {
    const canvas = document.createElement("canvas");
    canvas.width = v.videoWidth || 640;
    canvas.height = v.videoHeight || 480;
    canvas.getContext("2d").drawImage(v, 0, 0, canvas.width, canvas.height);
    canvas.toBlob((blob) => {
      if (blob) {
        showPreviewBlob(blob);
        setRegStatus("Đã chụp ảnh từ webcam. Bấm 'Đăng ký khuôn mặt này' để lưu.", false);
      }
    }, "image/jpeg", 0.92);
  }
}

async function captureFromEsp32() {
  const url = esp32CaptureUrl || "http://172.20.10.4/capture";
  setRegStatus("Đang chụp ảnh từ camera ESP32-S3...", false);
  try {
    const res = await fetch(url + "?t=" + Date.now());
    if (!res.ok) throw new Error("HTTP " + res.status);
    const blob = await res.blob();
    showPreviewBlob(blob);
    setRegStatus("Đã chụp từ ESP32-S3! Bấm 'Đăng ký khuôn mặt này' để lưu.", false);
  } catch (e) {
    setRegStatus("Không chụp được từ ESP32 (" + url + "). Hãy nạp lại code ESP32 mới và kiểm tra ESP32 đang online.", true);
  }
}

function onPickImageFile(ev) {
  const f = ev.target.files && ev.target.files[0];
  if (!f) return;
  showPreviewBlob(f);
  setRegStatus("Đã chọn ảnh: " + f.name + ". Bấm 'Đăng ký khuôn mặt này' để lưu.", false);
}

async function submitFaceRegister() {
  if (!regBlob) {
    setRegStatus("Bạn chưa chụp hoặc chọn ảnh khuôn mặt!", true);
    return;
  }
  const selVal = $("reg-select").value;
  const id = (selVal === "__new__") ? genNewId() : selVal;
  const name = $("reg-name").value.trim() || ("Bệnh nhân " + (Object.keys(PERSON_INFO).length + 1));
  const tray = Number($("reg-tray").value) || 1;
  const medicine = $("reg-medicine").value.trim();
  const color = (PERSON_INFO[id] && PERSON_INFO[id].color) || PALETTE[Object.keys(PERSON_INFO).length % PALETTE.length];

  const fd = new FormData();
  fd.append("person", id);
  fd.append("name", name);
  fd.append("tray", String(tray));
  fd.append("medicine", medicine);
  fd.append("color", color);
  fd.append("image", regBlob, id + ".jpg");

  setRegStatus("Đang kiểm tra khuôn mặt và lưu...", false);
  try {
    const res = await fetch(serverBaseUrl() + "/register", {
      method: "POST",
      headers: { "ngrok-skip-browser-warning": "true" },
      body: fd
    });
    const data = await res.json();
    if (!data.ok) {
      setRegStatus(data.error || "Đăng ký thất bại!", true);
      return;
    }
    PERSON_INFO = data.patients || PERSON_INFO;
    IMAGE_COUNTS = data.counts || IMAGE_COUNTS;
    await db.ref("patients").set(PERSON_INFO);
    renderPatientSelect();
    $("reg-select").value = id;
    onSelectPatientChange();
    renderPeople();
    setRegStatus(`Thành công! Đã lưu ${data.file} cho ${name} (Ngăn ${tray}, tổng ${data.count} ảnh).`, false);
    toast("Đăng ký khuôn mặt thành công", `${name} · ${data.count} ảnh`, "ok");
  } catch (e) {
    setRegStatus("Lỗi gửi ảnh tới server: " + e.message, true);
  }
}

async function loginUser(ev) {
  ev.preventDefault();
  const email = $("login-email").value.trim();
  const pass = $("login-pass").value;
  const errEl = $("login-err");
  const btn = $("btn-login");
  errEl.style.display = "none";
  btn.disabled = true;
  try {
    await auth.signInWithEmailAndPassword(email, pass);
  } catch (e) {
    let msg = "Đăng nhập thất bại: " + e.message;
    if (e.code === "auth/wrong-password" || e.code === "auth/invalid-credential") msg = "Sai email hoặc mật khẩu!";
    else if (e.code === "auth/user-not-found") msg = "Tài khoản không tồn tại!";
    else if (e.code === "auth/invalid-email") msg = "Email không hợp lệ!";
    errEl.textContent = msg;
    errEl.style.display = "block";
  } finally {
    btn.disabled = false;
  }
}

function logoutUser() {
  auth.signOut();
}

window.addEventListener("DOMContentLoaded", () => {
  const el = $("face-server-url");
  if (el) {
    const isHttps = location.protocol === "https:";
    const saved = localStorage.getItem("faceServerUrl");
    if (isHttps) {
      el.value = (saved && saved.startsWith("https://")) ? saved : "https://yeast-catnip-comfort.ngrok-free.dev";
    } else {
      el.value = saved || "http://127.0.0.1:5000";
    }
  }

  auth.onAuthStateChanged((user) => {
    const loginEl = $("login-screen");
    const appEl = $("app-main");
    if (user) {
      if (loginEl) loginEl.style.setProperty("display", "none", "important");
      if (appEl) appEl.style.display = "block";
      const lbl = $("user-email-lbl");
      if (lbl) lbl.textContent = user.email ? user.email.split("@")[0] + " · Thoát" : "Đăng xuất";
      syncFromServer();
    } else {
      if (loginEl) loginEl.style.setProperty("display", "flex", "important");
      if (appEl) appEl.style.display = "none";
    }
  });
});

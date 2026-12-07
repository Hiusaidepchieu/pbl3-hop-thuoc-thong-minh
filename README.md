# Hệ Thống Máy Cấp Thuốc Tự Động (PBL3 - Nhóm 4)

Hệ thống hộp thuốc thông minh sử dụng **ESP32-S3 CAM (OV5640)**, **3 Servo SG90**, **RTC DS3231**, **OLED SSD1306**, **Cảm biến hồng ngoại (IR)**, **Firebase Realtime Database / Auth / Hosting** và **Server nhận diện khuôn mặt Python (Flask + face_recognition)**.

## Cấu trúc thư mục
- smart_lock_v5/ — Firmware Arduino cho ESP32-S3
- ace_door/ — Server nhận diện khuôn mặt Python (ace_server.py, thư mục known/ và debug/ để trống)
- web/ — Giao diện Website (index.html, style.css, script.js, deploy tại https://hopthuocnhom4.web.app)
- o_stl_vo_hop_thuoc/ — File STL in 3D vỏ hộp thuốc

## Hướng dẫn chạy nhanh
1. **Server Python:** Cài lask, ace_recognition, pillow, 
umpy, sau đó chạy ace_door/chay_server.bat.
2. **ESP32-S3:** Mở smart_lock_v5/smart_lock_v5.ino bằng Arduino IDE (Board ESP32S3 Dev Module, OPI PSRAM), cập nhật Wi-Fi / FACE_SERVER_URL rồi nạp code.
3. **Website:** Mở web/index.html hoặc deploy lên Firebase Hosting (irebase deploy --only hosting).

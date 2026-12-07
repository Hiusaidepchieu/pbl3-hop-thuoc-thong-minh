@echo off
cd /d D:\pbl3\face_door
start "ngrok" ngrok http --url=yeast-catnip-comfort.ngrok-free.dev 5000
py -3.12 face_server.py
pause
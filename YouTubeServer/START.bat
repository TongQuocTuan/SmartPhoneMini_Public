@echo off
rem ============================================================================
rem  START.bat - YouTube server cho app YouTube tren dien thoai ESP32-S3.
rem  Bam dup vao file nay. Lan dau tu cai Python / yt-dlp / ffmpeg neu thieu.
rem  Giu cua so nay mo khi xem YouTube tren dien thoai (cung mang Wi-Fi).
rem  Neu Windows hoi tuong lua: chon "Allow" / "Cho phep" (mang Private).
rem ============================================================================
setlocal EnableExtensions
title YouTubeServer - dien thoai ESP32-S3
cd /d "%~dp0"

call :find_python
if not defined PY (
    echo Chua co Python. Dang cai bang winget...
    winget install --id Python.Python.3.12 -e --accept-source-agreements --accept-package-agreements
    call :find_python
)
if not defined PY (
    echo Khong cai duoc Python. Cai tay tu https://www.python.org roi chay lai.
    pause
    exit /b 1
)

call :find_ffmpeg
if not defined FF (
    echo Chua co ffmpeg. Dang cai bang winget...
    winget install --id Gyan.FFmpeg -e --accept-source-agreements --accept-package-agreements
    call :find_ffmpeg
)
if not defined FF (
    echo Khong cai duoc ffmpeg. Chay lai file nay sau khi cai ffmpeg.
    pause
    exit /b 1
)
for %%I in ("%FF%") do set "PATH=%%~dpI;%PATH%"

echo Dang cap nhat yt-dlp (YouTube doi lien, ban moi moi xem duoc)...
"%PY%" -m pip install -q -U --disable-pip-version-check yt-dlp
if errorlevel 1 echo (Khong cap nhat duoc yt-dlp - van thu chay ban dang co)

:run
"%PY%" server.py
echo.
echo Server da dung. Bam phim bat ky de chay lai, dong cua so de thoat.
pause >nul
goto :run

:find_python
set "PY="
for %%P in (python.exe py.exe) do if not defined PY for /f "delims=" %%Q in ('where %%P 2^>nul') do if not defined PY (
    echo %%Q | find /i "WindowsApps" >nul || set "PY=%%Q"
)
if not defined PY for /d %%D in ("%LOCALAPPDATA%\Programs\Python\Python3*") do if exist "%%D\python.exe" set "PY=%%D\python.exe"
if not defined PY for /d %%D in ("%ProgramFiles%\Python3*") do if exist "%%D\python.exe" set "PY=%%D\python.exe"
exit /b 0

:find_ffmpeg
set "FF="
for /f "delims=" %%Q in ('where ffmpeg 2^>nul') do if not defined FF set "FF=%%Q"
if not defined FF for /f "delims=" %%Q in ('dir /b /s "%LOCALAPPDATA%\Microsoft\WinGet\Packages\ffmpeg.exe" 2^>nul') do if not defined FF set "FF=%%Q"
exit /b 0

@echo off
rem The End of History 3D MOD kit: package a MOD.
rem Usually started by the kit editor menu History MOD Kit > Package MOD... (it saves and closes the editor first).
rem Without the editor: double-click this file (it asks which MOD), or PackageMod.bat <ModName>.
chcp 65001 >nul
set "MOD=%~1"
if not "%MOD%"=="" goto run
echo MODs in this kit:
set N=0
for /d %%D in ("%~dp0..\Plugins\*") do if exist "%%D\%%~nxD.uplugin" if /i not "%%~nxD"=="HistoryModKit" (
  set /a N+=1
  call echo   %%N%%  %%~nxD
  call set "MOD_%%N%%=%%~nxD"
)
if "%N%"=="0" (echo   There is no MOD. Make one in the kit editor: History MOD Kit ^> New MOD... & echo Press any key to close this window. & pause >nul & exit /b 2)
set /p PICK=Type the number of the MOD to package and press Enter: 
call set "MOD=%%MOD_%PICK%%%"
if "%MOD%"=="" (echo There is no MOD with that number. & echo Press any key to close this window. & pause >nul & exit /b 2)
:run
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0PackageMod.ps1" -ModName %MOD% %2 %3 %4 %5 %6
set RC=%ERRORLEVEL%
echo.
echo Press any key to close this window.
pause >nul
exit /b %RC%

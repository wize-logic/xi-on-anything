@echo off
rem Updates the HorizonXI game on a Wii SD card from this PC.
rem   tools\update_wii_game.bat F:\
rem Update the PC with the HorizonXI launcher first. See update_wii_game.py.
where py >nul 2>nul
if %errorlevel%==0 (
	py -3 "%~dp0update_wii_game.py" %*
) else (
	python "%~dp0update_wii_game.py" %*
)
exit /b %errorlevel%

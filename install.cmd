@echo off
rem Nyathon installer launcher: runs install.ps1 next to this file, passing every argument on
rem (install.cmd -Uninstall, install.cmd -Prefix "D:\Nyathon", ...). Nothing here needs admin.
setlocal
rem Opened alone from inside the zip (without Extract All)? Then install.ps1 is not beside this file.
if not exist "%~dp0install.ps1" (
    echo Extract the whole zip first ^(right-click it, Extract All...^), then run install.cmd from the extracted folder.
    if not defined NYATHON_NO_PAUSE pause
    exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
set "NYA_CODE=%errorlevel%"
rem Keep the window open only when the file was double-clicked, so the messages can be read.
rem %cmdcmdline% cannot tell: Explorer and PowerShell both start this script as cmd.exe /c "...install.cmd" ...
rem So ask who started the cmd.exe running this script: Explorer means a double-click. (Asked from a child
rem PowerShell: its parent is this cmd.exe, and that one's parent is Explorer, PowerShell, cmd, ...)
rem Set NYATHON_NO_PAUSE to any value to never pause (the tests do this).
if defined NYATHON_NO_PAUSE exit /b %NYA_CODE%
powershell -NoProfile -Command "$me = Get-CimInstance Win32_Process -Filter ('ProcessId=' + $PID); $cmd = Get-CimInstance Win32_Process -Filter ('ProcessId=' + $me.ParentProcessId); $top = Get-Process -Id $cmd.ParentProcessId -ErrorAction SilentlyContinue; if ($top.Name -eq 'explorer') { exit 0 }; exit 1" >nul 2>nul
if errorlevel 1 exit /b %NYA_CODE%
pause
exit /b %NYA_CODE%

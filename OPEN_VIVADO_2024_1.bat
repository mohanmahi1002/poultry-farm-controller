@echo off
setlocal EnableExtensions

rem Portable launcher for this project when extracted under E:\projects.
rem All project paths are calculated from this BAT file's own location.
set "PROJECT_ROOT=%~dp0"
set "TCL_SCRIPT=%PROJECT_ROOT%01_VIVADO\polutry_farm_kit\build_polutry_farm.tcl"
set "PROJECT_XPR=%PROJECT_ROOT%01_VIVADO\polutry_farm_kit\polutry_farm\polutry_farm.xpr"

if not exist "%TCL_SCRIPT%" (
  echo ERROR: Cannot find the integrated Vivado Tcl script:
  echo   "%TCL_SCRIPT%"
  echo Extract the complete ZIP into E:\projects and try again.
  pause
  exit /b 1
)

set "VIVADO_BAT="
if defined XILINX_VIVADO if exist "%XILINX_VIVADO%\bin\vivado.bat" set "VIVADO_BAT=%XILINX_VIVADO%\bin\vivado.bat"
if not defined VIVADO_BAT if defined VIVADO_HOME if exist "%VIVADO_HOME%\bin\vivado.bat" set "VIVADO_BAT=%VIVADO_HOME%\bin\vivado.bat"
if not defined VIVADO_BAT if exist "C:\Xilinx\Vivado\2024.1\bin\vivado.bat" set "VIVADO_BAT=C:\Xilinx\Vivado\2024.1\bin\vivado.bat"
if not defined VIVADO_BAT if exist "D:\Xilinx\Vivado\2024.1\bin\vivado.bat" set "VIVADO_BAT=D:\Xilinx\Vivado\2024.1\bin\vivado.bat"
if not defined VIVADO_BAT if exist "C:\Vivado\2024.1\bin\vivado.bat" set "VIVADO_BAT=C:\Vivado\2024.1\bin\vivado.bat"

if not defined VIVADO_BAT (
  for /f "delims=" %%V in ('where vivado.bat 2^>nul') do if not defined VIVADO_BAT set "VIVADO_BAT=%%V"
)

if not defined VIVADO_BAT (
  echo ERROR: Vivado 2024.1 was not found.
  echo Install Vivado 2024.1 or set XILINX_VIVADO / VIVADO_HOME to its install folder.
  echo Example: setx XILINX_VIVADO "C:\Xilinx\Vivado\2024.1"
  pause
  exit /b 2
)

echo Project root: "%PROJECT_ROOT%"
echo Vivado:      "%VIVADO_BAT%"
if exist "%PROJECT_XPR%" (
  echo Opening existing Vivado project...
  call "%VIVADO_BAT%" -mode gui -project "%PROJECT_XPR%"
) else (
  echo First run: building the Vivado project and block design...
  call "%VIVADO_BAT%" -mode gui -source "%TCL_SCRIPT%"
)
set "RC=%ERRORLEVEL%"
if not "%RC%"=="0" (
  echo Vivado returned exit code %RC%. Check the Vivado Tcl Console and log.
  pause
)
exit /b %RC%

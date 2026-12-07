@echo off
setlocal
set "GRADLE_VER=9.2.0"
set "GUH=%GRADLE_USER_HOME%"
if "%GUH%"=="" set "GUH=%USERPROFILE%\.gradle"
set "GRADLE_CMD="
for /d %%D in ("%GUH%\wrapper\dists\gradle-%GRADLE_VER%-*") do (
    for /d %%H in ("%%D\*") do (
        if exist "%%H\gradle-%GRADLE_VER%\bin\gradle.bat" (
            set "GRADLE_CMD=%%H\gradle-%GRADLE_VER%\bin\gradle.bat"
        )
    )
)
if "%GRADLE_CMD%"=="" set "GRADLE_CMD=gradle.bat"
call "%GRADLE_CMD%" %*
exit /b %ERRORLEVEL%

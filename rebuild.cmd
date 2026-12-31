@echo off
setlocal
chcp 65001 >nul
pushd "%~dp0native-rebuild" || exit /b 1
cmake --preset windows-release -B ../build-artifacts/verse-release || goto fail
cmake --build ../build-artifacts/verse-release --target LumeShell --parallel 6 || goto fail
popd
exit /b 0
:fail
popd
exit /b 1

@echo off
call "%~dp0Test-NativeHost.cmd" WorkerStateHostTests
exit /b %errorlevel%

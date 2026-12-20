@echo off
rem Horizon Riecoin RC9: GPU command line, same program as Ubuntu and Debian (dashboard, every card, pool).
rem Runs with the Python bundled in app\python; see the wiki page "GPU command line".
setlocal
set RIECOIN_CLI_ENGINE=gpu
"%~dp0..\..\app\python\python.exe" -c "import runpy,sys;d=sys.argv.pop(1);s=sys.argv.pop(1);sys.path.insert(0,d);runpy.run_path(s,run_name='__main__')" "%~dp0." "%~dp0riecoin_cli.py" %*
exit /b %ERRORLEVEL%

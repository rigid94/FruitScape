@echo off
rem FruitScape Host: double-click on the PC that runs RuneLite. Needs Python 3.9+ (python.org).
cd /d "%~dp0"
python -c "import numpy, PIL" 2>nul || python -m pip install -r requirements.txt
python fruitscape_host.py %*
pause

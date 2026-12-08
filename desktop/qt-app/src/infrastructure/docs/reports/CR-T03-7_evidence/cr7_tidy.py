# -*- coding: utf-8 -*-
import shutil, glob, os
from pathlib import Path
EV = Path(r'E:/Cache/RemoteStore/基于STM32的物联网数据采集上位机系统/desktop/qt-app/src/infrastructure/docs/reports/CR-T03-7_evidence')
RUN = Path(r'C:/Users/lt/AppData/Local/Temp/cr7_run')
for t in ['S1', 'S3', 'S4', 'S5']:
    src, dst = RUN / f'{t}_app.log', EV / f'{t}_app.log'
    if src.exists():
        shutil.copyfile(src, dst)
        print('copied', dst.name, dst.stat().st_size)
for pat in ['S3.db*', 'S4.db*', 'S5.db*', 'ui_read*', 'ui_read2*', 'visible_shot*', 'S1_screenshot.png', 'S5_screenshot.png', 'S1_qt-app.ini', 'S2_qt-app.ini', 'S3_qt-app.ini', 'S4_qt-app.ini', 'S5_qt-app.ini', 'tidy.ps1']:
    for f in EV.glob(pat):
        try:
            f.unlink(); print('removed', f.name)
        except Exception as e:
            print('keep', f.name, e)
print('--- remaining ---')
for f in sorted(EV.iterdir()):
    print(f.name, f.stat().st_size)

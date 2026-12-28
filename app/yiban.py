"""译伴 Windows desktop entry point."""
import os
import sys
import ctypes
from ctypes import wintypes
import json
import threading
import time
from pathlib import Path

HERE=Path(__file__).resolve().parent
os.chdir(HERE.parent)
sys.dont_write_bytecode=True
os.environ["OPENBLAS_NUM_THREADS"]="1"
os.environ["OMP_WAIT_POLICY"]="PASSIVE"
os.environ["KMP_BLOCKTIME"]="0"
os.environ["TOKENIZERS_PARALLELISM"]="false"
os.environ["QT_QPA_PLATFORM"]="windows"
os.environ.pop("QT_PLUGIN_PATH",None)
if (HERE.parent/"runtime"/"site"/"PySide6"/"plugins").exists():
    os.environ["QT_QPA_PLATFORM_PLUGIN_PATH"]=str(HERE.parent/"runtime"/"site"/"PySide6"/"plugins"/"platforms")

from PySide6.QtCore import Qt, QPoint, QRect, QSize, QTimer, Signal, QTime
from PySide6.QtGui import QIcon, QCursor, QGuiApplication, QAction
from PySide6.QtWidgets import QApplication, QMenu, QSystemTrayIcon, QMessageBox, QDialog
from panel import Panel, Transcript, PANEL_STYLE
from overlay import Selection, Floating, constrain, exclude_capture
from art import icon, BLUE, MUTED, brand, font
from translate import translate_blocks, forget
from listen import Session, output_devices, display_name, DeviceError
from reader import Reader, OcrError

WINDOW_TITLE="译伴 · 实时翻译"
WM_RESTORE=ctypes.windll.user32.RegisterWindowMessageW("Yiban.LiveReader.Restore.1")
SETTINGS=Path(os.environ.get("LOCALAPPDATA",str(HERE.parent)))/"YiBanLive"/"settings.json"
DEFAULTS={"both":[True,True],"px":[26,18],"device":"","quality":"fast","period":"650","alpha":80}


def load_settings():
    defaults=json.loads(json.dumps(DEFAULTS))
    try:
        cfg=json.loads(SETTINGS.read_text("utf8"))
        for key,options in {"alpha":(55,70,80,94),"quality":("fast","best"),
                            "period":("350","650","1200","2000")}.items():
            if cfg.get(key) in options:
                defaults[key]=cfg[key]
        if isinstance(cfg.get("device"),str):
            defaults["device"]=cfg["device"]
        for i in (0,1):
            if isinstance(cfg["both"][i],bool):
                defaults["both"][i]=cfg["both"][i]
            defaults["px"][i]=min([44,30][i],max([16,14][i],int(cfg["px"][i])))
    except (OSError,ValueError,IndexError,KeyError,TypeError,AttributeError):
        pass
    return defaults


class Main(Panel):
    dispatch=Signal(object)
    def __init__(self,testing=False):
        super().__init__()
        self.testing=testing
        self.prefs=load_settings() if not testing else json.loads(json.dumps(DEFAULTS))
        self.both_buttons=[]
        self.numbers=[]
        self.index=0
        self.state="idle"
        self.paused=False
        self.dialog=None
        self.order=0
        self.records=[]
        self.video_pos=None
        self.pop=None
        self.worker=None
        self.sessions=[]
        self.pick_windows=[]
        self.hotkeys={}
        self.region=None
        self.monitor=None
        self.closing=False
        self.dispatch.connect(self.invoke,Qt.QueuedConnection)
        self.capture_timer=QTimer(self)
        self.capture_timer.timeout.connect(self.snapshot)
        self.typing=QTimer(self)
        self.typing.setSingleShot(True)
        self.typing.timeout.connect(self.translate_input)
        self.build()
        self.setWindowIcon(QApplication.windowIcon())
        self.refresh_style()
        self.tray=QSystemTrayIcon(QApplication.windowIcon(),self)
        self.tray.setToolTip(WINDOW_TITLE)
        self.menu=QMenu()
        self.menu.setStyleSheet(PANEL_STYLE)
        for title,fn in [("打开译伴",self.restore),("翻译视频声音",self.video_key),
                         ("框选网页",self.pick),("暂停 / 继续",self.toggle_pause),
                         ("停止并返回",self.stop),("退出译伴",self.close)]:
            self.menu.addAction(title,fn)
        self.tray.setContextMenu(self.menu)
        self.tray.activated.connect(self.tray_select)
        if not testing:
            self.tray.show()
            self.register()
        self.goto(0)
        self.discover()
        self.center()

    def center(self):
        screen=QApplication.screenAt(QCursor.pos()) or QApplication.primaryScreen()
        constrain(self,screen.availableGeometry().center()-self.rect().center(),screen.availableGeometry())

    def discover(self):
        def enumerate_devices():
            try:
                names=output_devices()
                self.send(lambda:self.device_list(names))
            except Exception:
                pass
        threading.Thread(target=enumerate_devices,daemon=True).start()

    def device_list(self,names):
        if not names:
            return
        self.device.items={"":"系统默认播放设备",**{v:display_name(v) for v in names}}
        if self.device.value and self.device.value not in names:
            self.device.select("")

    def register(self):
        for n in range(4):
            self.hotkeys[n]=bool(ctypes.windll.user32.RegisterHotKey(ctypes.c_void_p(int(self.winId())),
                                                                       430+n,0x4002,0x77+n))
        if not all(self.hotkeys.values()):
            missing="、".join("Ctrl + F"+str(8+k) for k,v in self.hotkeys.items() if not v)
            QTimer.singleShot(1000,self,lambda:self.tray.showMessage("部分快捷键已被占用",missing+"，可使用窗口按钮操作。"))

    def nativeEvent(self,event_type,message):
        msg=wintypes.MSG.from_address(int(message))
        if msg.message==0x312 and 430<=msg.wParam<=433:
            if not self.dialog:
                QTimer.singleShot(0,self,[self.video_key,self.pick,self.toggle_pause,self.stop][msg.wParam-430])
            return True,0
        if WM_RESTORE and msg.message==WM_RESTORE:
            QTimer.singleShot(0,self,self.restore)
            return True,0
        return super().nativeEvent(event_type,message)

    def tray_select(self,reason):
        if reason==QSystemTrayIcon.Trigger:
            self.restore()

    def restore(self):
        if self.state=="picking":
            self.cancel_pick()
        self.showNormal()
        self.raise_()
        self.activateWindow()
        if self.state=="web":
            exclude_capture(self)
        if self.dialog:
            self.dialog.raise_()

    def send(self,fn):
        if not self.closing:
            self.dispatch.emit(fn)

    def invoke(self,fn):
        if not self.closing:
            fn()

    def guarded(self,key,fn):
        return lambda *args:self.send(lambda:fn(*args) if self.order==key else None)

    def configure(self,index,key,value):
        if key in ("both","px"):
            self.prefs[key][index]=value
        else:
            self.prefs[key]=value
        self.refresh_style()
        if not self.testing:
            try:
                SETTINGS.parent.mkdir(exist_ok=True,parents=True)
                tmp=SETTINGS.with_suffix(".tmp")
                tmp.write_text(json.dumps(self.prefs,ensure_ascii=False),encoding="utf8")
                tmp.replace(SETTINGS)
            except OSError:
                self.foot.setText("偏好设置无法保存，本次运行仍然有效。")

    def cycle_alpha(self):
        levels=(55,70,80,94)
        self.configure(0,"alpha",levels[(levels.index(self.prefs["alpha"])+1)%len(levels)])

    def step_size(self,idx,delta):
        size=max((16,14)[idx],min((44,30)[idx],self.prefs["px"][idx]+delta))
        self.configure(idx,"px",size)

    def refresh_style(self):
        for i in range(2):
            self.numbers[i].setText(str(self.prefs["px"][i]))
            for j,button in enumerate(self.both_buttons[i]):
                button.setChecked(self.prefs["both"][i]==(j==0))
        self.preview.size_px=self.prefs["px"][0]
        self.preview.both=self.prefs["both"][0]
        self.preview.opacity=self.prefs["alpha"]
        self.preview.update()
        self.read_demo.setText('<span style="font-size:'+str(min(21,self.prefs["px"][1]))+'px">日出时，城市苏醒。</span>'
                               + ('<br><span style="color:#c1c9e3;font-size:13px;">The city wakes up at sunrise.</span>' if self.prefs["both"][1] else ''))
        if self.pop:
            idx=int(self.pop.web)
            self.pop.present(self.prefs["px"][idx],self.prefs["both"][idx],self.prefs["alpha"])

    def goto(self,index):
        if self.index!=index:
            self.end_session()
        self.index=index
        self.stack.setCurrentIndex(index)
        for i,tab in enumerate(self.tabs):
            tab.setChecked(i==index)
            tab.setIcon(icon(tab.symbol,BLUE if i==index else MUTED))
        self.update_action()
        if index==2:
            self.edit.setFocus()

    def update_action(self):
        active=self.state in ("video","web")
        i=self.index
        self.action.setText("  停止翻译" if active else ["  开始视频翻译","  框选翻译区域","  翻译文本"][i])
        self.action.setIcon(icon("stop" if active else ["play","area","text"][i],"#fff"))
        key=3 if active else i
        self.hint.setText(f"Ctrl + F{8+key}")
        self.hint.setVisible(i!=2 and self.hotkeys.get(key,True))
        self.foot.setText(["播放英文视频，字幕会悬浮在屏幕下方","只识别框内的文字，按 Esc 可取消框选",
                           "文字在本机翻译，不会自动读取剪贴板"][i] if not active
                          else "翻译中，最小化主窗口可继续观看")
        for b in (self.frequency,self.device,self.quality):
            b.setEnabled(not active)
        if self.paused:
            self.foot.setText("翻译已暂停，按 Ctrl + F10 继续")
        self.tray.setToolTip(WINDOW_TITLE if not active else ("译伴 · 视频翻译中" if i==0 else "译伴 · 网页翻译中"))

    def history(self):
        self.display_dialog(False)

    def help(self):
        self.display_dialog(True)

    def display_dialog(self,guide):
        if self.dialog:
            self.dialog.raise_()
            return
        minimized=self.isMinimized()
        self.dialog=Transcript(None if minimized else self,self.records,guide)
        self.dialog.clear.connect(lambda:threading.Thread(target=forget,daemon=True).start())
        if minimized:
            self.dialog.setWindowFlag(Qt.WindowStaysOnTopHint,True)
        self.dialog.exec()
        self.dialog.deleteLater()
        self.dialog=None

    def remember(self,mode,en,zh):
        if zh and (not self.records or self.records[-1][2:]!=(en,zh)):
            self.records.append((QTime.currentTime().toString("HH:mm:ss"),mode,en,zh))
            del self.records[:-120]

    def trigger(self):
        if self.state!="idle":
            self.stop()
        elif self.index==0:
            self.video_key()
        elif self.index==1:
            self.pick()
        else:
            self.translate_input()

    def edited(self):
        self.order+=1
        self.typing.stop()
        self.copy_btn.setText(" 复制译文")
        if self.edit.toPlainText().strip():
            self.typing.start(450)
        else:
            self.result.clear()

    def paste_input(self):
        text=QApplication.clipboard().text()
        if text.strip():
            self.edit.setPlainText(text)
        else:
            self.foot.setText("剪贴板里没有文字。")

    def reset_input(self):
        self.edit.clear()
        self.result.clear()
        self.update_action()

    def copy_text(self):
        text=self.result.toPlainText()
        if text:
            QApplication.clipboard().setText(text)
            self.copy_btn.setText(" 已复制")

    def translate_input(self):
        self.typing.stop()
        if self.index!=2:
            return
        text=self.edit.toPlainText().strip()
        if not text:
            self.foot.setText("请先输入英文或点击粘贴。")
            return
        self.order+=1
        order=self.order
        self.foot.setText("正在本机翻译…")
        def display(items,done):
            zh="\n".join(t for _,t in items)
            bar=self.result.verticalScrollBar()
            pos=bar.value()
            self.result.setPlainText(zh)
            bar.setValue(pos)
            if done:
                self.remember("文本",text,zh)
                self.foot.setText("翻译完成，点击复制译文即可使用。")
        def work():
            try:
                translate_blocks(text,lambda:order!=self.order,self.guarded(order,display))
            except Exception as e:
                self.guarded(order,self.failed)(e)
        t=threading.Thread(target=work,daemon=True)
        self.sessions=[q for q in self.sessions if q.is_alive()]+[t]
        t.start()

    def video_key(self):
        if self.state=="video":
            self.stop()
            return
        self.end_session()
        self.goto(0)
        self.state="video"
        self.update_action()
        self.showMinimized()
        self.create_float(False)
        self.run_sound()

    def create_float(self,web):
        pop=self.pop=Floating(web)
        index=int(web)
        pop.finish.connect(self.stop)
        pop.reselect.connect(self.pick)
        pop.pause.connect(self.toggle_pause)
        pop.opacity_change.connect(self.cycle_alpha)
        pop.view_history.connect(self.history)
        pop.resized_text.connect(lambda delta:self.step_size(index,delta))
        pop.bilingual.connect(lambda:self.configure(index,"both",not self.prefs["both"][index]))
        if not web:
            screen=QApplication.screenAt(QCursor.pos()) or QApplication.primaryScreen()
            if self.video_pos:
                screen=QApplication.screenAt(self.video_pos) or screen
            area=screen.availableGeometry()
            pop.resize(min(area.width()-16,max(620,int(area.width()*.5))),140)
            self.refresh_style()
            dest=self.video_pos or QPoint(area.center().x()-pop.width()//2,
                                        area.bottom()-pop.height()-int(area.height()*.088))
            constrain(pop,dest,area)
            pop.parked=True
        else:
            self.refresh_style()
            area=self.monitor.availableGeometry()
            target=self.region.translated(self.monitor.geometry().topLeft())
            right=area.right()-target.right()
            left=target.left()-area.left()
            space=max(right,left)
            width=min(465,max(366,space-24))
            pop.resize(width,min(max(target.height()+96,300),min(area.height()-28,670)))
            if space>=width+10:
                x=target.right()+12 if right>=left else target.left()-width-12
                y=target.top()
            else:
                x=area.right()-width-12
                y=target.bottom()+12 if area.bottom()-target.bottom()>pop.height()+12 else area.top()+25
            constrain(pop,QPoint(x,y),area)
        pop.reveal()

    def run_sound(self):
        key=self.order
        self.seen_signal=False
        self.has_content=False
        self.pop.message("正在准备英文字幕…")
        def status(text):
            self.pop.status.setText("听取中")
            if not self.has_content:
                self.pop.message("等待英文语音…")
            if text.startswith("处理较慢"):
                self.pop.status.setText("已跳至最近")
        def cap(num,en,zh,final):
            self.has_content=True
            self.pop.show_caption(en,zh,final)
            if final:
                self.remember("视频",en,zh)
        def meter(level):
            if level>.0003:
                self.seen_signal=True
            self.pop.meter.set_level(level)
        def check():
            if key==self.order and not self.has_content and not self.seen_signal:
                self.pop.message("没听到声音，请播放视频或检查声音来源")
        self.worker=Session(self.prefs["device"], self.prefs["quality"]=="best",
                            self.guarded(key,status),self.guarded(key,cap),
                            self.guarded(key,meter),self.guarded(key,self.failed))
        self.worker.start()
        self.sessions.extend(self.worker.threads)
        QTimer.singleShot(7500,self,check)

    def pick(self):
        if self.state=="picking":
            self.cancel_pick()
            return
        self.end_session()
        self.goto(1)
        self.state="picking"
        self.showMinimized()
        key=self.order
        def begin():
            if key!=self.order:
                return
            for screen in QApplication.screens():
                pad=Selection(screen)
                self.pick_windows.append(pad)
                pad.chosen.connect(self.on_box)
                pad.cancelled.connect(self.cancel_pick)
                pad.show()
                pad.raise_()
            target=next((w for w in self.pick_windows if w.geometry().contains(QCursor.pos())),None)
            if target:
                target.activateWindow()
        QTimer.singleShot(185,self,begin)

    def cancel_pick(self):
        self.stop()

    def unpick(self):
        for pad in self.pick_windows:
            pad.hide()
            pad.deleteLater()
        self.pick_windows.clear()

    def on_box(self,screen,rect):
        if self.state!="picking":
            return
        self.unpick()
        self.monitor=screen
        self.region=QRect(rect)
        self.state="web"
        self.create_float(True)
        self.update_action()
        self.run_reader()

    def run_reader(self):
        key=self.order
        self.last_image=None
        self.read_in_progress=False
        def display(pairs,done):
            keep=self.read_in_progress and pairs[:1]==self.pop.pairs[:1]
            self.read_in_progress=not done
            self.pop.show_reading(pairs,done,keep)
            if done and pairs:
                self.remember("网页","\n".join(en for en,_ in pairs),"\n".join(zh for _,zh in pairs))
        self.worker=Reader(self.guarded(key,display),self.guarded(key,self.failed))
        self.sessions.append(self.worker.thread)
        self.capture_timer.start(int(self.prefs["period"]))
        QTimer.singleShot(150,self,lambda:self.snapshot() if key==self.order else None)

    def snapshot(self):
        if self.state!="web" or self.paused or not self.worker:
            return
        if self.monitor not in QApplication.screens():
            self.failed(OcrError("显示器已变更，请重新框选区域。"))
            return
        if not self.pop.protected and self.pop.geometry().intersects(
                self.region.translated(self.monitor.geometry().topLeft())):
            self.pop.info.setText("请将浮窗拖离所选区域")
            return
        r=self.region
        image=self.monitor.grabWindow(0,r.x(),r.y(),r.width(),r.height()).toImage()
        if image.isNull():
            self.pop.info.setText("无法读取画面，请重新框选")
            return
        image.setDevicePixelRatio(1.)
        # Compare reduced captures, ignoring the hardware pointer.
        small=image.scaled(min(image.width(),420),min(image.height(),260),
                           Qt.IgnoreAspectRatio,Qt.SmoothTransformation)
        if self.last_image is None or small!=self.last_image:
            self.last_image=small
            self.worker.replace(image)

    def halt_worker(self):
        self.order+=1
        self.capture_timer.stop()
        self.typing.stop()
        if self.worker:
            self.worker.close()
            self.worker=None
        self.last_image=None
        self.sessions=[t for t in self.sessions if t.is_alive()]

    def toggle_pause(self):
        if self.state not in ("video","web"):
            return
        self.paused=not self.paused
        self.pop.set_paused(self.paused)
        if self.paused:
            self.halt_worker()
            self.update_action()
            self.tray.setToolTip("译伴 · 翻译已暂停")
        else:
            self.update_action()
            if self.state=="web":
                self.run_reader()
            else:
                self.run_sound()

    def end_session(self):
        self.halt_worker()
        self.unpick()
        if self.pop:
            if not self.pop.web:
                self.video_pos=self.pop.pos()
            self.pop.hide()
            self.pop.deleteLater()
            self.pop=None
        if self.state=="web":
            ctypes.windll.user32.SetWindowDisplayAffinity(ctypes.c_void_p(int(self.winId())),0)
        self.region=None
        self.monitor=None
        self.state="idle"
        self.paused=False

    def stop(self):
        self.end_session()
        self.update_action()
        self.restore()
        self.discover()

    def failed(self,error):
        self.stop()
        if isinstance(error,(OcrError,DeviceError)):
            msg=str(error)
        else:
            msg="请保留程序目录中的 models 和 runtime 文件夹，再重新启动。"
            msg+=f"\n\n{type(error).__name__}  {str(error)[:180]}"
        QMessageBox.warning(self,"暂时无法翻译",msg)

    def closeEvent(self,event):
        if not self.closing:
            self.closing=True
            self.end_session()
            self.tray.hide()
            for n,ok in self.hotkeys.items():
                if ok:
                    ctypes.windll.user32.UnregisterHotKey(ctypes.c_void_p(int(self.winId())),430+n)
            if self.dialog:
                self.dialog.reject()
            event.accept()
            QApplication.quit()
        else:
            event.accept()


def main():
    kernel=ctypes.windll.kernel32
    kernel.CreateMutexW.restype=ctypes.c_void_p
    mutex=kernel.CreateMutexW(None,False,"Local\\YiBanLive.Translator.Instance.1")
    if mutex and kernel.GetLastError()==183:
        user=ctypes.windll.user32
        user.FindWindowW.restype=ctypes.c_void_p
        for _ in range(20):
            hwnd=user.FindWindowW(None,WINDOW_TITLE)
            if hwnd:
                user.PostMessageW(ctypes.c_void_p(hwnd),WM_RESTORE,0,0)
                break
            time.sleep(.08)
        return 0
    ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID("YiBan.LocalTranslator.1")
    app=QApplication(sys.argv[:1])
    app.setApplicationName("译伴")
    app.setWindowIcon(QIcon(str(HERE/"brand.ico")))
    app.setFont(font(14))
    app.setQuitOnLastWindowClosed(False)
    window=Main()
    window.show()
    rc=app.exec()
    if not window.closing:
        window.close()
    for t in window.sessions:
        t.join(2.0)
    return rc


if __name__=="__main__":
    try:
        result=main()
    except Exception as ex:
        ctypes.windll.user32.MessageBoxW(None,str(ex),"译伴启动失败",16)
        raise
    sys.exit(result)

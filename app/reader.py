"""Windows OCR. Only the selected rectangle enters the recognizer."""
import asyncio
import queue
import re
import threading
from translate import translate_blocks


class OcrError(RuntimeError):
    pass


def paragraphs(lines):
    groups, prev = [], None
    for line in lines:
        s = " ".join(line.text.split()).strip(" |")
        if not re.search(r"[A-Za-z]{2}", s):
            continue
        boxes = [word.bounding_rect for word in line.words]
        if not boxes:
            continue
        x = min(b.x for b in boxes)
        y = min(b.y for b in boxes)
        h = max(b.height for b in boxes)
        width = max(b.x + b.width for b in boxes) - x
        if prev:
            px, py, ph, pw = prev
            gap = y - py
            continuation = (
                .45*ph < gap < 2.15*max(ph,h) and .74 < h/ph < 1.36
                and abs(x-px) < max(ph * 3, pw * .19)
                and (pw > 11 * ph or s[0].islower())
                and not (s[0].isupper() and (pw < 17*ph or gap > 1.86*ph or h < ph*.87))
                and not re.search(r'[.!?:][”")\]]?$', groups[-1])
            )
            if continuation:
                if groups[-1].endswith("-") and s[0].islower():
                    groups[-1] = groups[-1][:-1] + s
                else:
                    groups[-1] += " " + s
            else:
                groups.append(s)
        else:
            groups.append(s)
        prev = x, y, max(1, h), width
    return "\n".join(groups)


class Reader:
    def __init__(self, progress, error):
        self.progress = progress
        self.error = error
        self.closed = threading.Event()
        self.queue = queue.Queue(maxsize=1)
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def close(self):
        self.closed.set()
        self.replace(None)

    def replace(self, image):
        try:
            self.queue.get_nowait()
        except queue.Empty:
            pass
        self.queue.put_nowait(image)

    def _run(self):
        try:
            import winrt.runtime
            winrt.runtime.init_apartment(winrt.runtime.ApartmentType.MULTI_THREADED)
            try:
                asyncio.run(self._read())
            finally:
                winrt.runtime.uninit_apartment()
        except Exception as e:
            if not self.closed.is_set():
                self.error(e)

    async def _read(self):
        from winrt.windows.globalization import Language
        from winrt.windows.media.ocr import OcrEngine
        from winrt.windows.graphics.imaging import SoftwareBitmap, BitmapAlphaMode, BitmapPixelFormat
        from winrt.windows.storage.streams import DataWriter
        from PySide6.QtCore import Qt
        from PySide6.QtGui import QImage

        ocr = OcrEngine.try_create_from_language(Language("en-US"))
        if ocr is None:
            raise OcrError("需要 Windows 英语文字识别组件。请在语言选项中安装英语的基本键入和光学字符识别。")
        last_done = None
        while not self.closed.is_set():
            image = self.queue.get()
            if image is None:
                return
            longest = max(image.width(), image.height())
            scale = min(2.25, min(3200, OcrEngine.max_image_dimension) / longest)
            if scale > 1.12 or scale < 1:
                image = image.scaled(round(image.width()*scale), round(image.height()*scale),
                                     Qt.IgnoreAspectRatio, Qt.SmoothTransformation)
            image = image.convertToFormat(QImage.Format_ARGB32)
            writer = DataWriter()
            writer.write_bytes(bytes(image.constBits()))
            sb = SoftwareBitmap.create_copy_from_buffer(writer.detach_buffer(), BitmapPixelFormat.BGRA8,
                                                        image.width(), image.height(), BitmapAlphaMode.IGNORE)
            del image
            try:
                result = await ocr.recognize_async(sb)
                text = paragraphs(result.lines)
            finally:
                sb.close()
                writer.close()
            if text != last_done and not self.closed.is_set():
                # A changing background (ads or video) must not starve the first result.
                started = False
                def progressive(items, done):
                    nonlocal started, last_done
                    started = True
                    last_done = text if done else None
                    self.progress(items, done)
                translate_blocks(text, lambda: self.closed.is_set() or
                                 (started and not self.queue.empty()), progressive)


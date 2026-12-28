"""Use the portable runtime. Only an in-memory test card is read by OCR."""
from pathlib import Path
import sys
import threading
import wave

import yiban
import numpy as np
from PySide6.QtGui import QImage, QPainter, QFont
from PySide6.QtWidgets import QApplication
from listen import Segmenter, speech_model
from reader import Reader
from translate import translate


def check_ocr():
    image = QImage(770, 108, QImage.Format_ARGB32)
    image.fill(0xffffffff)
    canvas = QPainter(image)
    canvas.setFont(QFont("Segoe UI", 21))
    canvas.drawText(24, 64, "The new library opens next week.")
    canvas.end()
    done = threading.Event()
    results, errors = [], []

    def display(pairs, complete):
        if complete:
            results.extend(pairs)
            done.set()

    def failure(error):
        errors.append(error)
        done.set()

    reader = Reader(display, failure)
    try:
        reader.replace(image)
        assert done.wait(30), "OCR timed out"
        if errors:
            raise errors[0]
        assert results and "library" in results[0][0] and "图书馆" in results[0][1], results
        print("OCR + translation:", results[0])
    finally:
        reader.close()
        reader.thread.join(3)


def check_speech(wav_file=None):
    segmenter = Segmenter(lambda *_: None)
    segmenter.step(np.zeros(512, dtype=np.float32))
    for precise in (False, True):
        model = speech_model(precise)
        print("Loaded", model.name)
        if wav_file:
            with wave.open(str(wav_file), "rb") as source:
                assert (source.getframerate(), source.getnchannels(), source.getsampwidth()) == (16000, 1, 2)
                data = np.frombuffer(source.readframes(112000), dtype="<i2").astype(np.float32) / 32768
            text = model.recognize(data, True)
            result = translate(text)
            assert text and result and result != text
            print(text, "->", result)


if __name__ == "__main__":
    app = QApplication([])
    assert "会议" in translate("The meeting will start at nine tomorrow morning.")
    check_ocr()
    check_speech(Path(sys.argv[1]) if len(sys.argv) > 1 else None)
    print("Smoke tests passed")

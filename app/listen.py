"""Local WASAPI output -> VAD -> incremental Whisper -> translation."""
import queue
import re
import threading
import time
from collections import deque
from translate import MODELS, translate

_pa_lock = threading.Lock()
_speech_lock = threading.Lock()
_speech = None


class DeviceError(RuntimeError):
    pass


def output_devices():
    import pyaudiowpatch as pa
    if not _pa_lock.acquire(timeout=0.1):
        return []
    try:
        with pa.PyAudio() as host:
            return [d["name"] for d in host.get_loopback_device_info_generator()]
    finally:
        _pa_lock.release()


def display_name(s):
    return s.replace(" [Loopback]", "").strip()


class EnglishSpeech:
    def __init__(self, name):
        import ctranslate2 as ct
        import tokenizers
        from feature_extractor import FeatureExtractor
        self.name = name
        path = MODELS / name
        self.model = ct.models.Whisper(str(path), device="cpu", compute_type="int8",
                                       inter_threads=1, intra_threads=4)
        self.tokenizer = tokenizers.Tokenizer.from_buffer((path / "tokenizer.json").read_bytes())
        self.prompt = [self.tokenizer.token_to_id(tag) for tag in ("<|startoftranscript|>", "<|notimestamps|>")]
        self.extract = FeatureExtractor()

    def recognize(self, samples, final):
        import ctranslate2 as ct
        import numpy as np
        # Keep the short segments centered in a low-latency decoding window.
        peak = np.max(np.abs(samples))
        if peak < 0.00008:
            return ""
        samples = samples * min(120.0, .82 / peak)
        mel = self.extract(np.pad(samples, (960, 4100)))
        frames = max(800, (mel.shape[1] + 99) // 100 * 100)
        mel = np.pad(mel, ((0, 0), (0, frames - mel.shape[1])), constant_values=mel.min())
        feat = ct.StorageView.from_array(np.ascontiguousarray(mel[None, :, :]))
        r = self.model.generate(feat, [self.prompt], beam_size=2 if final else 1, max_length=86,
                                return_scores=True, return_no_speech_prob=True,
                                suppress_tokens=[-1], suppress_blank=True, no_repeat_ngram_size=5)[0]
        if r.scores[0] < -1.05 or (r.no_speech_prob > .58 and r.scores[0] < -.45):
            return ""
        text = self.tokenizer.decode(r.sequences_ids[0]).strip()
        text = re.sub(r"\s+", " ", text)
        if len(text) > 45 + 25 * len(samples) / 16000 or not re.search(r'[a-zA-Z0-9]', text):
            return ""
        return text


def speech_model(high_quality):
    global _speech
    name = "small.en" if high_quality else "base.en"
    with _speech_lock:
        if _speech is None or _speech.name != name:
            _speech = None
            _speech = EnglishSpeech(name)
        return _speech


class Segmenter:
    """At 16 kHz, 512 samples per recurrent Silero step (32 ms)."""
    def __init__(self, submit, precise=False):
        import numpy as np
        import onnxruntime as ort
        ort.disable_telemetry_events()
        opts = ort.SessionOptions()
        opts.intra_op_num_threads = opts.inter_op_num_threads = 1
        opts.log_severity_level = 3
        self.vad = ort.InferenceSession((MODELS / "silero_vad_v6.onnx").read_bytes(),
                                       sess_options=opts, providers=["CPUExecutionProvider"])
        self.np = np
        self.h = self.c = np.zeros((1, 1, 128), np.float32)
        self.context = np.zeros(64, np.float32)
        self.lookback = deque(maxlen=8)
        self.parts = []
        self.seq = self.quiet = self.voiced = self.draft_at = 0
        self.submit = submit
        self.interval = 49 if precise else 34
        self.gain_peak = .02

    def step(self, x):
        np = self.np
        self.gain_peak = max(self.gain_peak * .965, float(np.max(np.abs(x))), .004)
        v = x * min(100., .75 / self.gain_peak)
        window = np.concatenate((self.context, v))[None, :]
        self.context = v[-64:]
        prob, self.h, self.c = self.vad.run(None, {"input": window, "h": self.h, "c": self.c})
        active = float(prob.item()) > (.32 if self.parts else .52)
        if not self.parts:
            if not active:
                self.lookback.append(x)
                return
            self.seq += 1
            self.parts = list(self.lookback)
            self.lookback.clear()
            self.voiced = self.quiet = 0
            self.draft_at = self.interval + len(self.parts)
        self.parts.append(x)
        if active:
            self.voiced += 1
            self.quiet = 0
        else:
            self.quiet += 1
        n = len(self.parts)
        # Prefer a natural pause. In continuous speech, cut near the quietest point.
        if self.quiet >= (6 if n > 135 else 11) or n >= 220:
            carry = []
            if n >= 220 and self.quiet < 4:
                energy = [float(np.dot(a, a)) for a in self.parts[-30:]]
                i = n - 30 + int(np.argmin(energy))
                carry = self.parts[i:]
                self.parts = self.parts[:i]
            if self.voiced >= 5:
                self.submit(self.seq, np.concatenate(self.parts), True)
            self.parts = carry
            if carry:
                self.seq += 1
                self.voiced = len(carry)
                self.draft_at = self.interval
            self.quiet = 0
        elif n >= self.draft_at and self.voiced >= 8 and self.quiet < 4:
            self.submit(self.seq, np.concatenate(self.parts), False)
            self.draft_at = n + self.interval


class Session:
    def __init__(self, device, precise, status, caption, meter, error):
        self.device, self.precise = device, precise
        self.status, self.caption, self.meter, self.error = status, caption, meter, error
        self.stop = threading.Event()
        self.pending = deque()
        self.condition = threading.Condition()
        self.threads = []
        self.audio = queue.Queue(150)

    def start(self):
        for job in (self.capture, self.consume):
            t = threading.Thread(target=self.guard, args=(job,), daemon=True)
            t.start()
            self.threads.append(t)

    def close(self):
        self.stop.set()
        with self.condition:
            self.condition.notify_all()

    def guard(self, job):
        try:
            job()
        except Exception as ex:
            if not self.stop.is_set():
                self.close()
                self.error(ex)

    def submit(self, seq, data, final):
        with self.condition:
            # A new draft supersedes all older drafts of that sentence.
            if self.pending and not self.pending[-1][2]:
                self.pending.pop()
            if len(self.pending) >= 4:
                self.pending.popleft()
                self.status("处理较慢，已跳至最近的声音")
            self.pending.append((seq, data, final))
            self.condition.notify()

    def consume(self):
        model = speech_model(self.precise)
        while not self.stop.is_set():
            with self.condition:
                self.condition.wait_for(lambda: self.pending or self.stop.is_set())
                if self.stop.is_set():
                    return
                seq, audio, final = self.pending.popleft()
            text = model.recognize(audio, final)
            if text and not self.stop.is_set():
                if not final and self.pending:
                    continue
                zh = translate(text, draft=not final)
                if not self.stop.is_set():
                    self.caption(seq, text, zh, final)

    def callback(self, data, frames, time_info, flags):
        if data and not self.stop.is_set():
            try:
                self.audio.put_nowait(data)
            except queue.Full:
                pass
        return (None, 0)

    def capture(self):
        import pyaudiowpatch as pa
        import soxr
        import numpy as np
        segments = Segmenter(self.submit, self.precise)
        with _pa_lock, pa.PyAudio() as host:
            if self.stop.is_set():
                return
            try:
                if self.device:
                    device = next(d for d in host.get_loopback_device_info_generator()
                                  if d["name"] == self.device)
                else:
                    device = host.get_default_wasapi_loopback()
                rate = int(device["defaultSampleRate"])
                ch = int(device["maxInputChannels"])
                if not device["isLoopbackDevice"] or not ch:
                    raise LookupError()
                stream = host.open(format=pa.paFloat32, channels=ch, rate=rate, input=True,
                                   frames_per_buffer=max(128, rate // 50),
                                   input_device_index=device["index"], stream_callback=self.callback)
            except (OSError, LookupError, StopIteration, ValueError) as e:
                raise DeviceError("无法连接播放设备。请在声音来源里选择当前耳机或扬声器，再重新开始。") from e
            try:
                self.status("正在听取电脑声音")
                resampler = soxr.ResampleStream(rate, 16000, 1, dtype="float32", quality="LQ")
                buf = np.empty(0, dtype=np.float32)
                last_meter = last_input = time.monotonic()
                idle = True
                while not self.stop.is_set():
                    try:
                        data = self.audio.get(timeout=.075)
                        x = np.frombuffer(data, dtype="<f4").reshape(-1, ch).mean(axis=1)
                        last_input = time.monotonic()
                        idle = False
                    except queue.Empty:
                        if not stream.is_active():
                            raise DeviceError("播放设备已断开。请重新选择声音来源。")
                        if idle:
                            continue
                        # WASAPI may stop delivering packets when the player pauses.
                        x = np.zeros(int(rate*.075), dtype=np.float32)
                        idle = time.monotonic() - last_input > .8
                    now = time.monotonic()
                    if now - last_meter > .085:
                        self.meter(float(np.max(np.abs(x))))
                        last_meter = now
                    buf = np.concatenate((buf, resampler.resample_chunk(x)))
                    pos = 0
                    while pos + 512 <= len(buf):
                        segments.step(buf[pos:pos+512])
                        pos += 512
                    buf = buf[pos:]
            finally:
                stream.close()

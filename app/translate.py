"""On-device English to Simplified Chinese translation. No networking."""
from collections import OrderedDict
import re
import threading
from pathlib import Path

MODELS = Path("models")
LOCK = threading.RLock()
_model = None
_cache = OrderedDict()

# Short web controls that a sentence translation model often misinterprets.
UI_WORDS = {
    "sign in": "登录", "log in": "登录", "sign up": "注册", "sign out": "退出登录",
    "log out": "退出登录", "home": "首页", "back": "返回", "next": "下一步",
    "search": "搜索", "help": "帮助", "download": "下载", "downloads": "下载",
    "settings": "设置", "share": "分享", "subscribe": "订阅", "save": "保存",
    "read more": "阅读全文", "learn more": "了解更多", "show more": "显示更多",
    "show less": "收起", "see more": "查看更多", "cancel": "取消", "continue": "继续",
    "buy now": "立即购买", "add to cart": "加入购物车", "about us": "关于我们",
    "play": "播放", "pause": "暂停", "replay": "重播", "comments": "评论",
    "privacy policy": "隐私政策", "terms of service": "服务条款", "accept all": "全部接受",
    "reject all": "全部拒绝", "history": "历史记录", "close": "关闭", "copy": "复制",
    "download now": "立即下载", "get started": "开始使用", "watch later": "稍后观看",
}


def _load():
    global _model
    if _model is None:
        import sentencepiece
        import ctranslate2
        path = MODELS / "en-zh"
        sp = sentencepiece.SentencePieceProcessor(model_proto=(path / "sentencepiece.model").read_bytes())
        tr = ctranslate2.Translator(str(path / "model"), device="cpu", compute_type="int8",
                                   inter_threads=1, intra_threads=4)
        _model = sp, tr
    return _model


def split_text(text):
    """Yield complete sentences when possible. Keep URLs and abbreviations intact."""
    for line in text.splitlines():
        line = " ".join(line.split())
        start = 0
        for match in re.finditer(r'(?<=[.!?])\s+(?=[A-Z0-9"“])', line):
            prefix = line[start:match.start()]
            if re.search(r'\b(?:Dr|Prof|Mrs?|Ms|St|Rev|Jr|Sr|No|Fig|e\.g|i\.e|[A-Za-z])\.$', prefix):
                continue
            yield from _shorten(prefix)
            start = match.end()
        yield from _shorten(line[start:])


def _shorten(s):
    while len(s) > 330:
        cut = max(s.rfind(mark, 145, 320) + 1 for mark in (", ", "; ", ": ", " — "))
        if cut < 145:
            cut = s.rfind(" ", 130, 320)
        if cut < 130:
            cut = 310
        yield s[:cut].strip()
        s = s[cut:].strip()
    if s.strip():
        yield s.strip()


def _format(tokens, src):
    text = "".join(tokens).replace("▁", " ").replace("<unk>", "").strip()
    if not re.search(r"[\u3400-\u9fff]", text):
        return text or src
    text = re.sub(r"(?<=[\u3400-\u9fff])\s+(?=[\u3400-\u9fff])", "", text)
    text = re.sub(r"(?<!\d),(?!\s*\d)|(?<=\d),(?!\d)|(?<!\d),(?=\d)", "，", text)
    text = text.translate(str.maketrans("!?;()", "！？；（）"))
    text = re.sub(r"(?<=[\u3400-\u9fff]):", "：", text)
    text = re.sub(r"(?<=[\u3400-\u9fff])\.(?=\s|$)|\.$", "。", text)
    text = re.sub(r"\s*([，。：？！；、])\s*", r"\1", text)
    text = re.sub("。{2,}", "。", text)
    if src[-1:] in ".?!" and text and text[-1] not in "。！？…!?.」”":
        text += {".": "。", "?": "？", "!": "！"}[src[-1]]
    return text


def batch(parts, beam=3):
    with LOCK:
        missing = []
        result = {}
        for text in dict.fromkeys(parts):
            key = (text, beam)
            if key in _cache:
                result[text] = _cache[key]
                _cache.move_to_end(key)
            elif text.casefold() in UI_WORDS:
                result[text] = UI_WORDS[text.casefold()]
            elif not re.search("[a-zA-Z]", text) or re.fullmatch(r"(?:https?://|www\.)\S+|\S+@\S+\.\S+", text):
                result[text] = text
            else:
                missing.append(text)
        if missing:
            sp, tr = _load()
            encoded = [sp.encode(t, out_type=str) for t in missing]
            out = tr.translate_batch(encoded, beam_size=beam, max_decoding_length=210,
                                     repetition_penalty=1.04, no_repeat_ngram_size=5,
                                     max_batch_size=6, replace_unknowns=True)
            for text, item in zip(missing, out):
                result[text] = _format(item.hypotheses[0], text)
                _cache[text, beam] = result[text]
        while len(_cache) > 512:
            _cache.popitem(last=False)
        return [result[text] for text in parts]


def forget():
    with LOCK:
        _cache.clear()


def translate(text, draft=False):
    pieces = list(split_text(text))
    return "".join(batch(pieces, 1 if draft else 3)) if pieces else ""


def translate_blocks(text, cancelled, progress):
    # Progressive updates for a whole screen or pasted article.
    pieces = list(split_text(text))
    pairs = []
    while pieces and not cancelled():
        count = 5 if pairs else 2
        group, pieces = pieces[:count], pieces[count:]
        pairs.extend(zip(group, batch(group)))
        if not cancelled():
            progress(pairs.copy(), not pieces)
    if not pairs and not cancelled():
        progress([], True)

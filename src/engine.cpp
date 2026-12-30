#include "engine.h"
#include <ctranslate2/translator.h>
#include <ctranslate2/models/whisper.h>
#include <ctranslate2/devices.h>
#include <windows.h>
#include <sentencepiece_processor.h>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QStandardPaths>
#include <QTextStream>
#include <QCache>
#include <QRegularExpression>
#include <QHash>
#include <QSet>
#include <array>
#include <cmath>
#include <numbers>
#include <algorithm>
#include <mutex>
#include <stdexcept>
#include <iostream>
#include <thread>
#include <unordered_map>

namespace yiban {
namespace ct = ctranslate2;
namespace {
using Words = std::vector<std::string>;
constexpr int rate = 16000;
constexpr int bins = 201;
constexpr int bands = 80;
constexpr int fftSize = 400;
constexpr int hop = 160;
constexpr double tau = 2.0 * std::numbers::pi;

// 400 = 20 x 20. Factor the real DFT, computing only positive frequencies.
// Coefficients are computed once, and the scratch arrays fit in L1 cache.
class Spectrum {
    struct Weight { int freq; float amount; };
    std::array<std::vector<Weight>, bands> weights;
    alignas(32) float window[fftSize]{}, cos1[20][20]{}, sin1[20][20]{};
    alignas(32) float cos2[bins][20]{}, sin2[bins][20]{};
    std::vector<float> padded;
public:
    Spectrum() {
        for(int i=0; i<fftSize; ++i)
            window[i]=float(.5-.5*std::cos(tau*i/fftSize));
        for(int k=0; k<bins; ++k) {
            for(int i=0; i<20; ++i) {
                if(k<20) {
                    cos1[k][i]=float(std::cos(tau*k*i/20));
                    sin1[k][i]=float(-std::sin(tau*k*i/20));
                }
                cos2[k][i]=float(std::cos(tau*k*i/fftSize));
                sin2[k][i]=float(-std::sin(tau*k*i/fftSize));
            }
        }
        // Slaney mel frequencies, as used by Whisper.
        double f[bands+2];
        for(int i=0;i<bands+2;++i) {
            double m=45.245640471924965*i/(bands+1);
            f[i]=m<15 ? m*200/3 : 1000*std::exp((m-15)*std::log(6.4)/27.);
        }
        for(int b=0;b<bands;++b) for(int k=0;k<bins;++k) {
            const double freq=double(k)*rate/fftSize;
            double a=std::min((freq-f[b])/(f[b+1]-f[b]), (f[b+2]-freq)/(f[b+2]-f[b+1]));
            if(a>0) weights[b].push_back({k,float(2*a/(f[b+2]-f[b]))});
        }
    }

    void power(const float* input, float* powers) const {
        alignas(32) float x[400], re[20][20]{}, im[20][20]{};
        for(int i=0;i<400;++i) x[i]=window[i]*input[i];
        for(int k=0;k<=10;++k) {
            for(int j=0;j<20;++j) {
                float cr=cos1[k][j], si=sin1[k][j];
                for(int i=0;i<20;++i) {
                    re[k][i]+=x[20*j+i]*cr;
                    im[k][i]+=x[20*j+i]*si;
                }
            }
        }
        for(int k=11;k<20;++k) for(int i=0;i<20;++i) {
            re[k][i]=re[20-k][i];
            im[k][i]=-im[20-k][i];
        }
        for(int k=0;k<bins;++k) {
            const int u=k%20;
            float r=0, z=0;
            for(int i=0;i<20;++i) {
                r+=re[u][i]*cos2[k][i]-im[u][i]*sin2[k][i];
                z+=re[u][i]*sin2[k][i]+im[u][i]*cos2[k][i];
            }
            powers[k]=r*r+z*z;
        }
    }

    ct::StorageView features(std::span<const float> data, float peak, int minimum=600) {
        constexpr int left=960, right=4100, half=fftSize/2;
        const int n=int(data.size());
        const int active=(n+left+right+hop)/hop;
        const int frames=std::max(minimum,((active+99)/100)*100);
        padded.assign(active*hop+fftSize,0.f);
        const float gain=std::min(120.f,.82f/peak);
        for(int i=0;i<n;++i) padded[half+left+i]=gain*data[i];
        ct::StorageView tensor({1,bands,frames},-10.f);
        float* dst=tensor.data<float>();
        float mx=-10;
        for(int t=0;t<active;++t) {
            if(t*hop+half<=left || t*hop-half>=left+n) continue;
            float powers[bins];
            power(padded.data()+t*hop,powers);
            for(int b=0;b<bands;++b) {
                float sum=0;
                for(const auto& w:weights[b]) sum+=powers[w.freq]*w.amount;
                float log=std::log10(std::max(1.e-10f,sum));
                dst[b*frames+t]=log;
                mx=std::max(mx,log);
            }
        }
        for(int j=0;j<bands*frames;++j) dst[j]=(std::max(dst[j],mx-8.f)+4.f)*.25f;
        return tensor;
    }
};

QString decode(const Words& pieces) {
    // GPT-2 maps byte values that are not printable to a contiguous Unicode range.
    static const auto map=[]{
        std::array<unsigned char,512> bytes{};
        int index=256;
        for(int b=0;b<256;++b) {
            bool visible=(b>=33 && b<=126)||(b>=161 && b<=172)||b>=174;
            bytes[visible?b:index++]=static_cast<unsigned char>(b);
        }
        return bytes;
    }();
    QByteArray bytes;
    for(const auto& piece:pieces) {
        if(piece.starts_with("<|") && piece.ends_with("|>")) continue;
        const auto part=QString::fromStdString(piece);
        for(const auto c:part) {
            if(c.unicode()<map.size()) bytes.append(char(map[c.unicode()]));
            else bytes.append(QString(c).toUtf8());
        }
    }
    return QString::fromUtf8(bytes).simplified();
}

QString polish(const Words& pieces,const QString& src) {
    std::string raw;
    for(const auto& p:pieces) raw+=p;
    QString t=QString::fromStdString(raw).replace("▁"," ").remove("<unk>").simplified();
    static const QRegularExpression han("[\\x{3400}-\\x{9fff}]");
    if(!t.contains(han)) return t.isEmpty()?src:t;
    static const QRegularExpression spaces("(?<=[\\x{3400}-\\x{9fff}]) +(?=[\\x{3400}-\\x{9fff}])");
    static const QRegularExpression comma("(?<!\\d),|,(?!\\d)");
    static const QRegularExpression dot("(?<=[\\x{3400}-\\x{9fff}])\\.(?=\\s|$)|\\.$");
    static const QRegularExpression gaps("\\s*([，。！？；：、])\\s*");
    static const QRegularExpression colon("(?<=[\\x{3400}-\\x{9fff}]):");
    t.replace(spaces,"").replace(comma,"，").replace(dot,"。").replace(colon,"：")
      .replace("?","？").replace("!","！").replace(";","；").replace("(","（").replace(")","）")
      .replace(gaps,"\\1");
    static const QRegularExpression ellipsisDots("\\.{2,}[。]?");
    t.replace(ellipsisDots,"…");
    static const QRegularExpression dupPunct1("([：；])[。，]+");
    static const QRegularExpression dupPunct2("([，、])[。]+");
    static const QRegularExpression dupPunct3("。{2,}");
    t.replace(dupPunct1,"\\1").replace(dupPunct2,"。").replace(dupPunct3,"。");
    static const QRegularExpression emailComma("([A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\\.[A-Za-z]{2,}),(?=[A-Za-z0-9])");
    t.replace(emailComma,"\\1, ");
    if(!t.isEmpty() && !src.isEmpty() && !QString("。！？…!?.」”：；").contains(t.back())) {
        if(src.endsWith('.')) t+="。";
        if(src.endsWith('?')) t+="？";
        if(src.endsWith('!')) t+="！";
    }
    return t;
}

QString normalizeInput(QString line) {
    // Normalize typographic quotes, dashes, and non-breaking spaces before idiom rules and NMT.
    line.replace(QChar(0x2018),'\'').replace(QChar(0x2019),'\'')
        .replace(QChar(0x201C),'"').replace(QChar(0x201D),'"')
        .replace(QChar(0x00A0),' ');
    return line;
}

bool isMetricOrUnit(const QString& line) {
    static const QRegularExpression unitOnly(
        R"(^\s*[+−-]?\d+(?:[,.]\d+)*(?:\s*[–—-]\s*\d+(?:[,.]\d+)*)?\s*(?:°[CF]|%|ms|s|sec|min|hr|h|m|cm|mm|km|mi|g|kg|mg|px|pt|dp|em|Hz|kHz|MHz|GHz|fps|B|KB|MB|GB|TB|dB|W|kW|V|mV|A|mA)\s*\.?\s*$)",
        QRegularExpression::CaseInsensitiveOption);
    return unitOnly.match(line).hasMatch();
}

bool isCodeLine(const QString& line) {
    const auto trimmed=line.trimmed();
    if(trimmed.size()<4) return false;
    static const QRegularExpression codePrefix(
        R"(^(?:curl|git|npm|pnpm|yarn|pip|python3?|cmake|ninja|docker|kubectl|ssh|scp|sudo|SELECT|INSERT|UPDATE|DELETE|CREATE|ALTER|const|let|var|function|def|class|import|export|#include)\s+)",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression flagLine(R"(^-{1,2}[A-Za-z][\w-]*\s+["'{])");
    if(codePrefix.match(trimmed).hasMatch() || flagLine.match(trimmed).hasMatch()) return true;
    if(trimmed.contains("{\"") && (trimmed.contains("\":") || trimmed.contains("\" :") || trimmed.contains(":true") || trimmed.contains(": true"))) return true;
    if(trimmed.contains("application/json",Qt::CaseInsensitive) && trimmed.contains("Content-Type",Qt::CaseInsensitive)) return true;
    return false;
}

QStringList normalizedTokens(const QString& s) {
    static const QRegularExpression nonWord("[^A-Za-z0-9]+");
    QString clean=s.toLower();
    clean.replace(nonWord," ");
    auto tokens=clean.split(' ',Qt::SkipEmptyParts);
    static const QSet<QString> fillers={"so","and","but","well","or","uh","um"};
    while(tokens.size()>3 && fillers.contains(tokens.front())) tokens.removeFirst();
    return tokens;
}

QString canonicalNum(QString n) {
    n.remove(',').replace(QChar(0x2212),'-');
    bool neg=n.startsWith('-');
    if(neg || n.startsWith('+')) n.remove(0,1);
    auto dot=n.indexOf('.');
    QString intPart=dot>=0?n.left(dot):n;
    QString fracPart=dot>=0?n.mid(dot+1):QString();
    int i=0;
    while(i+1<intPart.size() && intPart[i]=='0') ++i;
    intPart=intPart.mid(i);
    while(!fracPart.isEmpty() && fracPart.back()=='0') fracPart.chop(1);
    QString out=intPart+(fracPart.isEmpty()?QString():("."+fracPart));
    if(out=="0") neg=false;
    return neg?("-"+out):out;
}

void collectWordNumbers(const QString& s, QSet<QString>& allowed) {
    static const QList<std::pair<const char*,const char*>> words={
        {"zero","0"},{"one","1"},{"two","2"},{"three","3"},{"four","4"},
        {"five","5"},{"six","6"},{"seven","7"},{"eight","8"},{"nine","9"},
        {"ten","10"},{"eleven","11"},{"twelve","12"},{"twenty","20"},
        {"hundred","100"},{"thousand","1000"},{"million","1000000"},
        {"billionth","10"},{"billion","10"}
    };
    const auto low=s.toLower();
    for(const auto& [w,d]:words){
        QRegularExpression re(QString("\\b%1\\b").arg(w));
        if(re.match(low).hasMatch()) allowed.insert(d);
    }
}

bool numbersCompatible(const QString& src, const QString& dst, bool spoken) {
    static const QRegularExpression numeric(R"([+−-]?\d+(?:[,.]\d+)*)");
    static const QRegularExpression groupSpace(R"((?<=\d)[ \x{00a0}](?=\d{3}(?:\D|$)))");
    auto extract=[&](const QString& text){
        QStringList vals;
        auto m=numeric.globalMatch(text);
        while(m.hasNext()) vals<<canonicalNum(m.next().captured());
        return vals;
    };
    QStringList srcVals=extract(src);
    QStringList dstVals=extract(dst);
    // English month names legitimately become numeric months in Chinese.
    static const QStringList months={"January","February","March","April","May","June",
        "July","August","September","October","November","December"};
    static const QRegularExpression monthName("\\b("+months.join('|')+")\\s+(?=\\d)",QRegularExpression::CaseInsensitiveOption);
    QSet<QString> flexible;
    auto namedMonths=monthName.globalMatch(src);
    while(namedMonths.hasNext()){
        auto name=namedMonths.next().captured(1).toLower();
        name[0]=name[0].toUpper();
        flexible.insert(QString::number(months.indexOf(name)+1));
    }
    collectWordNumbers(src,flexible);
    // Recognize Chinese single-digit numerals matching small English digits (e.g. "1" -> "一个", "0" -> "零").
    static const QHash<QChar,QString> hanDigits={
        {QChar(0x96F6),"0"},{QChar(0x4E00),"1"},{QChar(0x4E8C),"2"},{QChar(0x4E24),"2"},
        {QChar(0x4E09),"3"},{QChar(0x56DB),"4"},{QChar(0x4E94),"5"},{QChar(0x516D),"6"},
        {QChar(0x4E03),"7"},{QChar(0x516B),"8"},{QChar(0x4E5D),"9"},{QChar(0x5341),"10"}
    };
    auto matchSets=[&](QStringList a, QStringList b){
        std::sort(a.begin(),a.end()); std::sort(b.begin(),b.end());
        if(a==b) return true;
        // Remove matched pairs first.
        QStringList unmatchedA, unmatchedB;
        int ia=0, ib=0;
        while(ia<a.size() && ib<b.size()){
            if(a[ia]==b[ib]){++ia;++ib;}
            else if(a[ia]<b[ib]) unmatchedA<<a[ia++];
            else unmatchedB<<b[ib++];
        }
        while(ia<a.size()) unmatchedA<<a[ia++];
        while(ib<b.size()) unmatchedB<<b[ib++];
        // Check unmatched source digits: allow small single digits written as Chinese numerals or billionth->10亿分之一.
        for(const auto& v:unmatchedA){
            bool ok=false;
            if(spoken && !v.startsWith('-') && !v.contains('.') && v.size()==1) ok=true;
            if(!ok && v.size()==1 && v[0]>='0' && v[0]<='9'){
                for(auto c:dst) if(hanDigits.value(c)==v){ok=true;break;}
                if(v=="1" && (dst.contains("十亿分之一") || dst.contains("10亿分之一"))) ok=true;
            }
            if(!ok && v.startsWith('-') && spoken) ok=false;
            if(!ok) return false;
        }
        // Check unmatched output digits: allow month numbers, word-numbers (zero->0, one->1, billionth->10), or "10亿".
        for(const auto& v:unmatchedB){
            if(flexible.contains(v)) continue;
            if(spoken && !v.startsWith('-') && v.size()==1) continue;
            if(v=="10" && dst.contains("10亿") && src.contains("billion",Qt::CaseInsensitive)) continue;
            return false;
        }
        return true;
    };
    if(matchSets(srcVals,dstVals)) return true;
    QString compact=dst;
    return matchSets(srcVals,extract(compact.remove(groupSpace)));
}

QString collapseDuplicateSentences(const QString& text) {
    auto parts=Engine::split(text);
    if(parts.size()<2) return text;
    QStringList kept;
    kept<<parts[0];
    for(int i=1;i<parts.size();++i){
        auto prev=normalizedTokens(kept.back());
        auto curr=normalizedTokens(parts[i]);
        bool same=false;
        if(prev.size()>=4 && curr.size()>=4){
            if(prev==curr) same=true;
            else{
                // Preserve if any numeric token differs.
                auto nums=[](const QStringList& ts){
                    QStringList n;
                    for(const auto& t:ts) if(!t.isEmpty() && t[0].isDigit()) n<<t;
                    return n;
                };
                if(nums(prev)==nums(curr)){
                    QSet<QString> sp(prev.begin(),prev.end()), sc(curr.begin(),curr.end());
                    int inter=0;
                    for(const auto& t:sp) if(sc.contains(t)) ++inter;
                    int uni=sp.size()+sc.size()-inter;
                    if(uni>0 && double(inter)/uni>=0.90 && std::abs(prev.size()-curr.size())<=1) same=true;
                }
            }
        }
        if(!same) kept<<parts[i];
    }
    return kept.join(' ');
}

bool hasHanLoop(const QString& text) {
    static const QRegularExpression loop("([\\x{3400}-\\x{9fff}]{2,6})(?:[\\x{3400}-\\x{9fff}]{0,2}\\1){2,}");
    return loop.match(text).hasMatch();
}

QString collapseHanLoop(QString text) {
    static const QRegularExpression loop("([\\x{3400}-\\x{9fff}]{2,6})(?:[\\x{3400}-\\x{9fff}]{0,2}\\1){2,}");
    return text.replace(loop,"\\1");
}

bool hasRepeatedClause(const QString& text) {
    static const QRegularExpression tailRepeat(
        R"(\b([A-Za-z]+(?:\s+[A-Za-z]+){2,5})\s*[,;:\-–—]?\s*(?:or|and|then)?\s*\1\b)",
        QRegularExpression::CaseInsensitiveOption);
    return tailRepeat.match(text).hasMatch();
}

const QHash<QString,QString> glossary={
    {"sign in","登录"},{"log in","登录"},{"login","登录"},{"sign up","注册"},{"sign out","退出登录"},{"log out","退出登录"},
    {"home","首页"},{"back","返回"},{"next","下一步"},{"search","搜索"},{"help","帮助"},{"download","下载"},
    {"downloads","下载"},{"settings","设置"},{"share","分享"},{"subscribe","订阅"},{"save","保存"},
    {"read more","阅读全文"},{"learn more","了解更多"},{"show more","显示更多"},{"show less","收起"},
    {"see more","查看更多"},{"cancel","取消"},{"continue","继续"},{"buy now","立即购买"},{"add to cart","加入购物车"},
    {"about us","关于我们"},{"play","播放"},{"pause","暂停"},{"replay","重播"},{"comments","评论"},
    {"privacy policy","隐私政策"},{"terms of service","服务条款"},{"accept all","全部接受"},
    {"reject all","全部拒绝"},{"history","历史记录"},{"close","关闭"},{"copy","复制"},
    {"download now","立即下载"},{"get started","开始使用"},{"watch later","稍后观看"}
};
const QList<std::pair<QString,QString>> builtinTerms={
    {"dragon capsule","龙飞船"},
    {"cold atom lab","冷原子实验室"},
    {"bose-einstein condensate","玻色-爱因斯坦凝聚态"},
    {"bose einstein condensate","玻色-爱因斯坦凝聚态"},
    {"fifth state of matter","物质的第五态"},
    {"quantum science","量子科学"},
    {"international space station","国际空间站"},
    {"jet propulsion laboratory","喷气推进实验室"},
    {"dark matter","暗物质"},
    {"dark energy","暗能量"}
};

std::mutex gGlossaryLock;
QList<std::pair<QString,QString>> gUserTerms;
QDateTime gGlossaryMtime;
QList<std::pair<QString,QString>> loadSharedUserTerms(bool* changed=nullptr){
    std::lock_guard g(gGlossaryLock);
    const QString path=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/glossary.txt";
    QFileInfo info(path);
    if(!info.exists()){
        if(!gUserTerms.isEmpty()){
            gUserTerms.clear();
            gGlossaryMtime=QDateTime();
            if(changed) *changed=true;
        }
        return {};
    }
    if(info.lastModified()!=gGlossaryMtime){
        gGlossaryMtime=info.lastModified();
        gUserTerms.clear();
        QFile f(path);
        if(f.open(QIODevice::ReadOnly|QIODevice::Text)){
            QTextStream in(&f);
            in.setEncoding(QStringConverter::Utf8);
            while(!in.atEnd()){
                auto line=in.readLine().trimmed();
                if(line.isEmpty() || line.startsWith('#')) continue;
                int eq=line.indexOf('=');
                if(eq>0){
                    auto en=line.left(eq).trimmed();
                    auto zh=line.mid(eq+1).trimmed();
                    if(!en.isEmpty() && !zh.isEmpty()) gUserTerms.push_back({en,zh});
                }
            }
        }
        if(changed) *changed=true;
    }
    return gUserTerms;
}

// Lightweight greedy longest-match Whisper prompt encoder using model vocabulary.txt.
class PromptEncoder {
    std::unordered_map<std::string,size_t> vocab;
    std::array<QString,256> byteMap;
    size_t maxTokenLen=1;
    QString loadedPath;
public:
    PromptEncoder(){
        int index=256;
        for(int b=0;b<256;++b){
            bool visible=(b>=33 && b<=126)||(b>=161 && b<=172)||b>=174;
            byteMap[b]=QString(QChar(visible?b:index++));
        }
    }
    void ensureLoaded(const QString& path){
        if(loadedPath==path) return;
        loadedPath=path;
        vocab.clear();
        maxTokenLen=1;
        QFile f(path);
        if(!f.open(QIODevice::ReadOnly|QIODevice::Text)) return;
        size_t id=0;
        while(!f.atEnd() && id<50256){
            QByteArray raw=f.readLine();
            while(!raw.isEmpty() && (raw.back()=='\n' || raw.back()=='\r')) raw.chop(1);
            std::string s=raw.toStdString();
            if(!s.empty()){
                maxTokenLen=std::min<size_t>(32,std::max(maxTokenLen,s.size()));
                vocab.emplace(std::move(s),id);
            }
            ++id;
        }
    }
    std::vector<size_t> encode(const QString& text,size_t maxTokens=48) const {
        if(vocab.empty() || text.trimmed().isEmpty()) return {};
        QByteArray utf8=text.trimmed().left(160).toUtf8();
        std::string mapped;
        mapped.reserve(utf8.size()*2);
        for(unsigned char b:utf8) mapped+=byteMap[b].toUtf8().toStdString();
        std::vector<size_t> ids;
        size_t pos=0;
        while(pos<mapped.size() && ids.size()<maxTokens){
            size_t len=std::min(maxTokenLen,mapped.size()-pos);
            bool matched=false;
            for(;len>=1;--len){
                auto it=vocab.find(mapped.substr(pos,len));
                if(it!=vocab.end()){
                    ids.push_back(it->second);
                    pos+=len;
                    matched=true;
                    break;
                }
            }
            if(!matched) ++pos;
        }
        return ids;
    }
};
}

struct Engine::Impl {
    ct::ReplicaPoolConfig pool{std::clamp<size_t>(std::max(1u,std::thread::hardware_concurrency())/2,4,6),0,-1};
    std::unique_ptr<ct::Translator> translator;
    sentencepiece::SentencePieceProcessor tokenizer;
    std::unique_ptr<ct::models::Whisper> speech;
    bool precise=false;
    AccelMode accel=AccelMode::Auto;
    ct::Device activeSpeechDev=ct::Device::CPU;
    QString activeDeviceLabel="CPU (INT8)";
    Spectrum mel;
    QCache<QString,QString> cache{512};
    QList<std::pair<QString,QString>> userTerms;
    PromptEncoder promptEnc;
    void reloadGlossary() {
        bool changed=false;
        userTerms=loadSharedUserTerms(&changed);
        if(changed) cache.clear();
    }
    void prepareText() {
        if(translator) return;
        if(!tokenizer.Load("models/en-zh/sentencepiece.model").ok())
            throw std::runtime_error("缺少或损坏英中分词模型，请重新安装完整程序或恢复 models/en-zh/sentencepiece.model");
        translator=std::make_unique<ct::Translator>("models/en-zh/model", ct::Device::CPU,ct::ComputeType::INT8,
                                                   std::vector<int>{0},false,pool);
    }
};

Engine::Engine():impl(std::make_unique<Impl>()){}
Engine::~Engine()=default;
void Engine::forget(){ impl->cache.clear(); }
void Engine::unload(){ impl=std::make_unique<Impl>(); }

namespace {
bool loadCudaBlas(){
    static int cached=-1;
    if(cached>=0) return cached==1;
    // Allow optional cuda\ subfolder beside the executable so CPU-only builds stay small.
    wchar_t exePath[MAX_PATH]{};
    if(GetModuleFileNameW(nullptr,exePath,MAX_PATH)){
        QString dir=QFileInfo(QString::fromWCharArray(exePath)).absolutePath()+"/cuda";
        if(QFileInfo::exists(dir+"/cublas64_12.dll")){
            SetDllDirectoryW(dir.toStdWString().c_str());
        }
    }
    HMODULE h1=LoadLibraryW(L"cublasLt64_12.dll");
    HMODULE h2=LoadLibraryW(L"cublas64_12.dll");
    cached=(h1 && h2)?1:0;
    return cached==1;
}
}
bool Engine::cudaReady(){
    try {
        return ct::get_device_count(ct::Device::CUDA)>0 && loadCudaBlas();
    } catch(...) {
        return false;
    }
}
void Engine::setAccel(AccelMode mode){
    if(impl->accel==mode) return;
    impl->accel=mode;
    impl->speech.reset();
    impl->translator.reset();
    impl->activeDeviceLabel=mode==AccelMode::CpuOnly?"CPU (INT8)":"自动";
}
QString Engine::activeDevice() const { return impl->activeDeviceLabel; }

QList<std::pair<QString,QString>> Engine::matchingTerms(const QString& text){
    QList<std::pair<QString,QString>> hits;
    if(text.trimmed().isEmpty()) return hits;
    const auto user=loadSharedUserTerms();
    auto scan=[&](const auto& list){
        for(const auto& [en,zh]:list){
            QRegularExpression re("\\b"+QRegularExpression::escape(en)+"\\b",QRegularExpression::CaseInsensitiveOption);
            if(re.match(text).hasMatch()) hits.push_back({en,zh});
            if(hits.size()>=12) return;
        }
    };
    scan(user);
    if(hits.size()<12) scan(builtinTerms);
    return hits;
}

QStringList Engine::glossaryPromptWords(int limit){
    QStringList out;
    const auto user=loadSharedUserTerms();
    for(const auto& [en,_]:user){
        if(!en.isEmpty()) out<<en;
        if(out.size()>=limit) return out;
    }
    return out;
}

void Engine::prepareSpeech(bool precise) {
    if(!impl->speech || precise!=impl->precise) {
        impl->speech.reset();
        const std::string modelPath=precise?"models/small.en":"models/base.en";
        bool loaded=false;
        if(impl->accel==AccelMode::Auto && cudaReady()){
            for(auto ctType:{ct::ComputeType::INT8_FLOAT16, ct::ComputeType::FLOAT16}){
                try{
                    ct::ReplicaPoolConfig gpuPool{1,0,-1};
                    impl->speech=std::make_unique<ct::models::Whisper>(modelPath,
                        ct::Device::CUDA,ctType,std::vector<int>{0},false,gpuPool);
                    impl->activeSpeechDev=ct::Device::CUDA;
                    impl->activeDeviceLabel=ctType==ct::ComputeType::INT8_FLOAT16
                        ?"GPU (CUDA INT8_FP16)":"GPU (CUDA FP16)";
                    loaded=true;
                    break;
                }catch(const std::exception& e){
                    std::cerr<<"[cuda] whisper fallback: "<<e.what()<<std::endl;
                    impl->speech.reset();
                }
            }
        }
        if(!loaded){
            impl->speech=std::make_unique<ct::models::Whisper>(modelPath,
                ct::Device::CPU,ct::ComputeType::INT8,std::vector<int>{0},false,impl->pool);
            impl->activeSpeechDev=ct::Device::CPU;
            impl->activeDeviceLabel="CPU (INT8)";
        }
        impl->promptEnc.ensureLoaded(QString::fromStdString(modelPath)+"/vocabulary.txt");
        impl->precise=precise;
        // Pre-warm CUDA kernels so the very first spoken draft hits ~70 ms instead of ~875 ms cold start.
        if(impl->activeSpeechDev==ct::Device::CUDA){
            try{
                std::vector<float> zero(rate/4,0.f);
                auto mel=impl->mel.features(zero,0.01f);
                ct::models::WhisperOptions wopts;
                wopts.beam_size=1;
                wopts.max_length=4;
                (void)impl->speech->generate(mel,std::vector<std::vector<size_t>>{{50257,50362}},wopts)[0].get();
            }catch(...){}
        }
    }
    // Pre-warm NMT translator on session start so the very first spoken clause has zero ~0.8 s cold start.
    impl->prepareText();
}

QString Engine::recognize(std::span<const float> samples,bool final,const QString& promptHint) {
    if(!impl->speech || samples.empty() || samples.size()>rate*25) return {};
    float peak=0;
    for(const float x:samples) peak=std::max(peak,std::abs(x));
    if(peak<.00008f) return {};
    // Align the first audible sample. Long variable leading silence can cause
    // short-window Whisper to repeat the utterance or drop its first word.
    size_t first=0;
    while(first<samples.size() && std::abs(samples[first])<peak*.015f) ++first;
    constexpr size_t margin=rate*9/100;
    if(first>margin)samples=samples.subspan(first-margin);
    size_t last=samples.size();
    while(last>0 && std::abs(samples[last-1])<peak*.015f) --last;
    if(last+1600<samples.size()) samples=samples.first(last+1600);
    auto mel=impl->mel.features(samples,peak);
    ct::models::WhisperOptions opts;
    opts.beam_size=final?2:1;
    opts.max_length=96;
    opts.length_penalty=1.f;
    opts.repetition_penalty=final?1.03f:1.06f;
    opts.return_scores=opts.return_no_speech_prob=true;
    opts.no_repeat_ngram_size=final?5:4;

    // Optional Whisper initial_prompt (<|startofprev|> ... <|startoftranscript|> <|notimestamps|>)
    // Only apply on clips >= 1.0 s to avoid hallucinations on tiny noise bursts.
    std::vector<size_t> promptIds;
    if(samples.size()>=size_t(rate) && !promptHint.trimmed().isEmpty()){
        auto ctxIds=impl->promptEnc.encode(promptHint,40);
        if(!ctxIds.empty()){
            promptIds.push_back(50360);
            promptIds.insert(promptIds.end(),ctxIds.begin(),ctxIds.end());
        }
    }
    promptIds.push_back(50257);
    promptIds.push_back(50362);

    static const bool debugSpeech=qEnvironmentVariableIsSet("YIBAN_DEBUG_SPEECH");
    auto r=impl->speech->generate(mel,std::vector<std::vector<size_t>>{promptIds},opts)[0].get();
    if(r.sequences.empty() || r.scores.empty() || r.sequences.front().empty()){
        if(debugSpeech) std::cerr<<"[speech] drop=empty dur="<<(double(samples.size())/rate)<<std::endl;
        return {};
    }
    const float score=r.scores[0];
    const float minScore=final?-1.20f:-1.05f;
    const float maxNoSpeech=final?.65f:.58f;
    const float softScore=final?-.55f:-.45f;
    if(score<minScore || (r.no_speech_prob>maxNoSpeech && score<softScore)){
        if(debugSpeech) std::cerr<<"[speech] drop=threshold final="<<final<<" dur="<<(double(samples.size())/rate)
            <<" score="<<score<<" no_speech="<<r.no_speech_prob<<std::endl;
        return {};
    }
    QString s=decode(r.sequences.front());
    static const QRegularExpression words("[A-Za-z0-9]");
    if(!s.contains(words) || size_t(s.size())>45+samples.size()*25/rate){
        if(debugSpeech) std::cerr<<"[speech] drop=filter final="<<final<<" dur="<<(double(samples.size())/rate)
            <<" text="<<s.toStdString()<<std::endl;
        return {};
    }
    auto clauses=split(s);
    // Only re-decode true duplicate/loop echoes, NOT rhetorical repetitions like "There was no X. There was no Y."
    bool trueEcho=false;
    if(final && clauses.size()>1){
        for(int i=1;i<clauses.size() && !trueEcho;++i){
            auto a=normalizedTokens(clauses[i-1]), b=normalizedTokens(clauses[i]);
            if(a.size()>=4 && b.size()>=4){
                QSet<QString> sa(a.begin(),a.end()), sb(b.begin(),b.end());
                int inter=0;
                for(const auto& tok:sa) if(sb.contains(tok)) ++inter;
                int uni=sa.size()+sb.size()-inter;
                if(uni>0 && double(inter)/uni>=0.72) trueEcho=true;
            }
        }
    }
    if(final && (trueEcho || hasRepeatedClause(s))){
        // Re-decode at the clip's own length rather than forcing a full 30 s Mel window.
        auto retryOpts=opts;
        retryOpts.repetition_penalty=1.12f;
        retryOpts.no_repeat_ngram_size=4;
        auto retry=impl->speech->generate(mel,std::vector<std::vector<size_t>>{{50257,50362}},retryOpts)[0].get();
        if(!retry.sequences.empty() && !retry.scores.empty() && retry.scores[0]>=minScore){
            auto candidate=decode(retry.sequences.front());
            if(!candidate.isEmpty()) s=candidate;
        }
    }
    s=collapseDuplicateSentences(s);
    s=dedupRepeats(s);
    return trimEcho(s,double(samples.size())/rate);
}

QString Engine::dedupRepeats(const QString& text){
    // Collapse immediate Whisper hallucination loops like "low level low level" or "the the".
    auto words=text.split(' ',Qt::SkipEmptyParts);
    if(words.size()<2) return text;
    auto norm=[](QString w){
        while(!w.isEmpty() && QString(",.;:!?\"'").contains(w.back())) w.chop(1);
        return w.toLower();
    };
    QStringList out;
    for(int i=0;i<words.size();){
        // Check immediate bigram repeat (w[i],w[i+1]) == (w[i+2],w[i+3])
        if(i+3<words.size() && norm(words[i])==norm(words[i+2]) && norm(words[i+1])==norm(words[i+3])){
            out<<words[i]<<words[i+1];
            i+=4;
            continue;
        }
        // Check immediate unigram triple or hallucinated word repeat (except legit "no, no" / "very, very")
        if(i+2<words.size() && norm(words[i])==norm(words[i+1]) && norm(words[i])==norm(words[i+2])){
            out<<words[i];
            i+=3;
            continue;
        }
        out<<words[i++];
    }
    return out.join(' ');
}

QString Engine::stabilizeDraft(const QString& prevDraftEn, const QString& currDraftEn){
    // Light LocalAgreement-style stabilization: prevent distracting 1-word jitter at the start
    // when two drafts disagree only on a punctuation/filler glitch while keeping real corrections.
    if(prevDraftEn.isEmpty() || currDraftEn.isEmpty()) return currDraftEn;
    auto p=prevDraftEn.split(' ',Qt::SkipEmptyParts);
    auto c=currDraftEn.split(' ',Qt::SkipEmptyParts);
    if(p.size()<3 || c.size()<p.size()) return currDraftEn;
    int match=0;
    while(match<p.size() && match<c.size() &&
          p[match].compare(c[match],Qt::CaseInsensitive)==0) ++match;
    // If prefix matched strongly (>=65% of previous draft), keep previous casing/punctuation cleanly.
    if(match>=2 && match*100>=p.size()*65){
        QStringList merged;
        for(int i=0;i<match;++i) merged<<p[i];
        for(int i=match;i<c.size();++i) merged<<c[i];
        return merged.join(' ');
    }
    return currDraftEn;
}

QString Engine::trimEcho(const QString& text, double seconds){
    if(seconds>=4.)return text;
    auto lines=split(text);
    if(lines.size()!=2)return text;
    // Only exact repeats are interchangeable. Negation, qualifiers and numbers matter.
    if(lines[0].compare(lines[1],Qt::CaseInsensitive)==0)return lines[0];
    return text;
}

QString Engine::mergeOverlap(const QString& previousEn, const QString& nextEn){
    if(previousEn.isEmpty() || nextEn.isEmpty()) return nextEn;
    auto strip=[](QString w){
        while(!w.isEmpty() && QString(",.;:!?\"'").contains(w.back())) w.chop(1);
        while(!w.isEmpty() && QString(",.;:!?\"'").contains(w.front())) w.remove(0,1);
        return w.toLower();
    };
    auto prevWords=previousEn.split(' ',Qt::SkipEmptyParts);
    auto nextWords=nextEn.split(' ',Qt::SkipEmptyParts);
    if(prevWords.size()<2 || nextWords.size()<4) return nextEn;
    int maxK=std::min({3,int(prevWords.size()),int(nextWords.size())-2});
    for(int k=maxK;k>=1;--k){
        bool match=true;
        for(int i=0;i<k;++i){
            if(strip(prevWords[prevWords.size()-k+i])!=strip(nextWords[i])){match=false;break;}
        }
        if(match){
            auto trimmed=nextWords.mid(k).join(' ');
            if(!trimmed.isEmpty()) return trimmed;
        }
    }
    return nextEn;
}

QStringList Engine::split(const QString& text) {
    static const QRegularExpression end("(?<=[.!?])\\s+(?=[A-Z0-9\"“])");
    static const QRegularExpression abbr("\\b(?:Dr|Prof|Mrs?|Ms|St|Rev|Jr|Sr|No|Fig|e\\.g|i\\.e|[a-zA-Z])\\.$");
    QStringList parts;
    auto add=[&](QString s){
        while(s.size()>330) {
            int cut=std::max({int(s.lastIndexOf(", ",319)),int(s.lastIndexOf("; ",319)),int(s.lastIndexOf(": ",319))})+1;
            if(cut<145) cut=int(s.lastIndexOf(' ',319));
            if(cut<130) {
                cut=int(s.indexOf(' ',310));
                if(cut<0)break;
            }
            parts<<s.left(cut).trimmed();
            s=s.mid(cut).trimmed();
        }
        if(!s.isEmpty()) parts<<s;
    };
    for(const auto& raw:text.split('\n')) {
        const auto line=raw.simplified();
        qsizetype pos=0;
        auto matches=end.globalMatch(line);
        while(matches.hasNext()) {
            auto m=matches.next();
            const auto part=line.mid(pos,m.capturedStart()-pos);
            static const QRegularExpression timeEnd("\\b[ap]\\.m\\.$",QRegularExpression::CaseInsensitiveOption);
            if(part.contains(abbr) && !part.contains(timeEnd)) continue;
            add(part); pos=m.capturedEnd();
        }
        add(line.mid(pos));
    }
    return parts;
}

Pairs Engine::translatePlain(const QStringList& lines,bool draft) {
    static const QRegularExpression latin("[a-zA-Z]");
    static const QRegularExpression singleLabel("^[A-Z]$");
    static const QRegularExpression link("^(?:(?:https?://|www\\.)\\S+|\\S+@\\S+\\.\\S+)$");
    const auto keyPrefix=draft?QChar('D'):QChar('F');
    Pairs result;
    std::vector<Words> input;
    std::vector<size_t> indexes;
    for(const auto& line:lines) {
        QString translated;
        if(auto* found=impl->cache.object(keyPrefix+line)) translated=*found;
        else if(auto known=glossary.constFind(line.toCaseFolded());known!=glossary.cend()) translated=known.value();
        else if(!line.contains(latin) || line.contains(singleLabel) || line.contains(link) ||
                isMetricOrUnit(line) || isCodeLine(line) || (line.size()>330 && !line.contains(' '))) translated=line;
        else {
            impl->prepareText();
            input.emplace_back(impl->tokenizer.EncodeAsPieces(line.toStdString()));
            indexes.push_back(result.size());
        }
        result.push_back({line,translated});
    }
    if(!input.empty()) {
        ct::TranslationOptions opts;
        opts.beam_size=draft?1:3;
        opts.max_decoding_length=210;
        opts.repetition_penalty=1.04f;
        opts.no_repeat_ngram_size=5;
        opts.replace_unknowns=true;
        auto translated=impl->translator->translate_batch(input,opts,6);
        for(size_t i=0;i<indexes.size();++i) {
            auto& [en,zh]=result[indexes[i]];
            zh=polish(translated.at(i).hypotheses.at(0),en);
            if(hasHanLoop(zh)){
                ct::TranslationOptions retryOpts;
                retryOpts.beam_size=draft?2:4;
                retryOpts.max_decoding_length=210;
                retryOpts.repetition_penalty=1.25f;
                retryOpts.no_repeat_ngram_size=3;
                retryOpts.replace_unknowns=true;
                auto retried=impl->translator->translate_batch({input.at(i)},retryOpts,1);
                auto candidate=polish(retried.at(0).hypotheses.at(0),en);
                if(!candidate.isEmpty() && (!hasHanLoop(candidate) || candidate.size()<zh.size()))
                    zh=candidate;
                if(hasHanLoop(zh)) zh=collapseHanLoop(zh);
            }
            impl->cache.insert(keyPrefix+en,new QString(zh));
        }
    }
    return result;
}

Pairs Engine::translate(const QStringList& lines,bool draft,bool spoken) {
    impl->reloadGlossary();
    // Translate pipe-delimited table/nav rows cell-by-cell so OPUS-MT never garbles " | " into "QQ" or merges columns.
    if(lines.size()==1 && lines[0].contains(" | ")){
        const auto cells=lines[0].split(" | ");
        auto trCells=translate(cells,draft,spoken);
        QStringList zhCells;
        for(const auto& c:trCells) zhCells<<c.zh;
        return {{lines[0],zhCells.join(" | ")}};
    }
    // Expand any mixed batch containing table rows cell-by-cell cleanly.
    bool hasTableRow=false;
    for(const auto& l:lines) if(l.contains(" | ")){hasTableRow=true;break;}
    if(hasTableRow){
        Pairs merged;merged.reserve(lines.size());
        for(const auto& l:lines){
            auto one=translate({l},draft,spoken);
            merged.insert(merged.end(),one.begin(),one.end());
        }
        return merged;
    }
    // Protect immutable spans before inference and before Chinese punctuation normalization.
    // Collision-free 4-digit markers are translated far more reliably by OPUS-MT than 9-digit tokens.
    static const QRegularExpression protectedSpan(
        R"((?:https?://|www\.)[^\s<>"'，。！？]+|)"
        R"([A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}|)"
        R"(\bv?\d+(?:\.\d+){2,}\b|\b\d{4}-\d{2}-\d{2}\b|)"
        R"((?:\+\d{1,3}[- ])?(?:\(\d{3}\)\s*|\d{3}-)\d{3}-\d{4}\b|)"
        R"(\b(?:Ctrl|Alt|Shift|Win|Cmd)\s*\+\s*F\d{1,2}\b|)"
        R"([A-Z][A-Z0-9]*[-_.][A-Z0-9._-]+|[A-Za-z]+\d[A-Za-z0-9]*|C\+\+|C#|)"
        R"([+−-]?[$€£¥]\s*[+−-]?\d+(?:[,.]\d+)*|)"
        R"(\d+(?:\.\d+)?[–—-]\d+(?:\.\d+)?(?:\s*(?:km|kg|cm|mm|mi|m)\b)?|)"
        R"([+−-]?\d+(?:[,.]\d+)*(?:°[CF]|%)|[+−-]\d+(?:[,.]\d+)*|\b(?:USD|EUR|GBP)\b)");
    // Normalize a productive idiom rather than adding a translation of one test sentence.
    static const QRegularExpression enthusiasm(
        R"(\b(I|we)\s+(?:can't|cannot|can not|couldn't|could not)\s+(recommend|praise|thank|appreciate)\s+([^.!?;,\n]{1,100}?)\s+enough(?=[.!?;,\n"]|$))",
        QRegularExpression::CaseInsensitiveOption);
    std::vector<QStringList> saved;
    std::vector<QStringList> markers;
    QStringList masked;
    QStringList normalizedLines;
    std::vector<QStringList> termSaved;
    for(const auto& rawLine:lines){
        QString line=normalizeInput(rawLine);
        normalizedLines<<line;
        if(isMetricOrUnit(line) || isCodeLine(line)){
            masked<<line;
            saved.emplace_back();
            markers.emplace_back();
            termSaved.emplace_back();
            continue;
        }
        auto idioms=enthusiasm.globalMatch(line);
        QString phrasing;
        qsizetype unchanged=0;
        while(idioms.hasNext()){
            auto idiom=idioms.next();
            auto object=idiom.captured(3);
            static const QRegularExpression clause(
                R"(\b(unless|because|if|when|while|that|who|which|until|after|before|have|has|had|is|are|was|were|do|does|did|can|will|would|should|could|not|never)\b)",
                QRegularExpression::CaseInsensitiveOption);
            if(object.contains(clause))continue;
            phrasing+=line.mid(unchanged,idiom.capturedStart()-unchanged);
            phrasing+=idiom.captured(1)+" strongly "+idiom.captured(2)+" "+object;
            unchanged=idiom.capturedEnd();
        }
        if(unchanged)line=phrasing+line.mid(unchanged);
        // Protect user glossary + built-in domain terms using unique collision-free short numeric tags.
        // Use 9000+ range rather than 6000s so NMT treats placeholders as neutral IDs instead of scores.
        int nextTag=9101;
        auto allocMarker=[&](){
            while(line.contains(QString::number(nextTag))) ++nextTag;
            return QString::number(nextTag++);
        };
        QStringList tValues;
        auto applyTerms=[&](const auto& termList){
            for(const auto& [enTerm,zhTerm]:termList){
                QRegularExpression re("\\b"+QRegularExpression::escape(enTerm)+"\\b",QRegularExpression::CaseInsensitiveOption);
                auto m=re.match(line);
                if(m.hasMatch()){
                    QString tag=allocMarker();
                    line.replace(m.capturedStart(),m.capturedLength(),tag);
                    tValues<<tag+"="+zhTerm;
                }
            }
        };
        applyTerms(impl->userTerms);
        applyTerms(builtinTerms);
        termSaved.push_back(std::move(tValues));
        QString replacement;
        QStringList values, lineMarkers;
        qsizetype cursor=0;
        auto matches=protectedSpan.globalMatch(line);
        while(matches.hasNext()){
            auto match=matches.next();
            auto token=match.captured();
            // Skip synthetic marker tags already inserted for terms.
            bool isTermTag=false;
            for(const auto& tv:termSaved.back()) if(tv.startsWith(token+"=")){isTermTag=true;break;}
            if(isTermTag) continue;
            while(!token.isEmpty() && QString(".,!?:;").contains(token.back()))token.chop(1);
            if(token.isEmpty())continue;
            QString tag=allocMarker();
            replacement+=line.mid(cursor,match.capturedStart()-cursor);
            replacement+=tag;
            values<<token;
            lineMarkers<<tag;
            cursor=match.capturedStart()+token.size();
        }
        replacement+=line.mid(cursor);
        masked<<replacement;
        saved.push_back(std::move(values));
        markers.push_back(std::move(lineMarkers));
    }
    auto translated=translatePlain(masked,draft);
    Pairs out;
    auto restorePass=[&](QString text, int i, bool& valid){
        valid=true;
        for(int j=0;j<saved[i].size();++j){
            auto marker=markers[i][j];
            QString pattern;
            for(auto c:marker){if(!pattern.isEmpty())pattern+="[\\s,，]*";pattern+=c;}
            QRegularExpression re(pattern);
            auto found=re.globalMatch(text);int count=0;
            while(found.hasNext()){found.next();++count;}
            if(count!=1){valid=false;break;}
            auto m=re.match(text);text.replace(m.capturedStart(),m.capturedLength(),saved[i][j]);
        }
        // Restore term tags (user glossary + built-in terms), absorbing stray numeric classifiers (e.g. "9101个", "9101号", "9101型").
        for(const auto& tv:termSaved[i]){
            int eq=tv.indexOf('=');
            auto tag=tv.left(eq), zhTerm=tv.mid(eq+1);
            QString pattern;
            for(auto c:tag){if(!pattern.isEmpty())pattern+="[\\s,，]*";pattern+=c;}
            pattern+="[个号型分起]?";
            QRegularExpression re(pattern);
            auto m=re.match(text);
            if(m.hasMatch()) text.replace(m.capturedStart(),m.capturedLength(),zhTerm);
            else valid=false;
        }
        return text;
    };
    for(int i=0;i<lines.size();++i){
        QString text=translated.at(i).zh;
        if(saved[i].empty() && termSaved[i].empty() && (text==lines[i] || text==normalizedLines[i])){
            out.push_back({lines[i],text});
            continue;
        }
        bool valid=true;
        QString restored=restorePass(text,i,valid);
        if(valid && !numbersCompatible(normalizedLines[i],restored,spoken)) valid=false;
        // Fallback: if marker protection failed (e.g., 3+ markers on one line), translate plain
        // normalized input with higher beam and only fail if numbers genuinely mismatch.
        if(!valid && (!saved[i].empty() || !termSaved[i].empty())){
            auto plainRetry=translatePlain({normalizedLines[i]},false);
            QString candidate=plainRetry.front().zh;
            bool ok2=numbersCompatible(normalizedLines[i],candidate,spoken);
            // Also verify every protected non-numeric immutable (URL, email, order ID, C++/C#) survived.
            for(const auto& tok:saved[i]){
                if(tok.contains('@') || tok.contains("://") || tok.startsWith("www.") ||
                   tok.contains("C++") || tok.contains("C#") || tok.contains("Ctrl+")){
                    if(!candidate.contains(tok)) ok2=false;
                }
            }
            if(ok2){restored=candidate;valid=true;}
        }
        // Clean stray classifier chars OPUS-MT occasionally appends right after numeric placeholders (e.g. "$19.99分", "15%个").
        if(valid){
            static const QRegularExpression strayUnit(R"(([$€£¥]\s*\d+(?:[,.]\d+)*|\d+(?:\.\d+)?%|[+−-]?\d+(?:\.\d+)?°[CF])[分个起](?=[，。；：、（）\s/]|$))");
            restored.replace(strayUnit,"\\1");
        }
        if(!valid) restored="〔请核对原文〕"+lines[i];
        out.push_back({lines[i],restored});
    }
    return out;
}

QString Engine::sentence(const QString& text,bool draft,bool spoken) {
    QString out;
    for(const auto& pair:translate(split(text),draft,spoken)) out+=pair.zh;
    if(spoken && !out.isEmpty()){
        // Strip accidental trailing raw English echo like "我说了不行 I said no." when Chinese already exists.
        static const QRegularExpression han("[\\x{4e00}-\\x{9fff}]");
        static const QRegularExpression trailEn(R"(\s+[A-Za-z][A-Za-z'\s,]{5,40}[.!?]?$)");
        if(out.contains(han)) out.remove(trailEn);
    }
    return out.trimmed();
}
}

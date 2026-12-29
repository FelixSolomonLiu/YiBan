#include "engine.h"
#include <ctranslate2/translator.h>
#include <ctranslate2/models/whisper.h>
#include <sentencepiece_processor.h>
#include <QFile>
#include <QCache>
#include <QRegularExpression>
#include <QHash>
#include <array>
#include <cmath>
#include <numbers>
#include <algorithm>
#include <stdexcept>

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
    if(!t.isEmpty() && !src.isEmpty() && !QString("。！？…!?.」”").contains(t.back())) {
        if(src.endsWith('.')) t+="。";
        if(src.endsWith('?')) t+="？";
        if(src.endsWith('!')) t+="！";
    }
    return t;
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
}

struct Engine::Impl {
    ct::ReplicaPoolConfig pool{4,0,-1};
    std::unique_ptr<ct::Translator> translator;
    sentencepiece::SentencePieceProcessor tokenizer;
    std::unique_ptr<ct::models::Whisper> speech;
    bool precise=false;
    Spectrum mel;
    QCache<QString,QString> cache{512};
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

void Engine::prepareSpeech(bool precise) {
    if(impl->speech && precise==impl->precise) return;
    impl->speech.reset();
    impl->speech=std::make_unique<ct::models::Whisper>(precise?"models/small.en":"models/base.en",
        ct::Device::CPU,ct::ComputeType::INT8,std::vector<int>{0},false,impl->pool);
    impl->precise=precise;
}

QString Engine::recognize(std::span<const float> samples,bool final) {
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
    opts.max_length=86;
    opts.length_penalty=1.f;
    opts.return_scores=opts.return_no_speech_prob=true;
    opts.no_repeat_ngram_size=5;

    auto r=impl->speech->generate(mel,std::vector<std::vector<size_t>>{{50257,50362}},opts)[0].get();
    if(r.sequences.empty() || r.scores.empty() || r.sequences.front().empty())return {};
    const float score=r.scores[0];
    if(score<-1.05f || (r.no_speech_prob>.58f && score<-.45f))return {};
    QString s=decode(r.sequences.front());
    static const QRegularExpression words("[A-Za-z0-9]");
    if(!s.contains(words) || size_t(s.size())>45+samples.size()*25/rate) return {};
    auto clauses=split(s);
    if(final && clauses.size()>1 &&
       clauses[0].section(' ',0,2).compare(clauses[1].section(' ',0,2),Qt::CaseInsensitive)==0){
        // Re-decode suspicious short-window echoes with Whisper's full context.
        // Do not delete a clause based on word overlap, which can erase corrections.
        auto full=impl->mel.features(samples,peak,3000);
        auto retry=impl->speech->generate(full,std::vector<std::vector<size_t>>{{50257,50362}},opts)[0].get();
        if(!retry.sequences.empty() && !retry.scores.empty() && retry.scores[0]>=-1.05f){
            auto candidate=decode(retry.sequences.front());
            if(!candidate.isEmpty())s=candidate;
        }
    }
    return trimEcho(s,double(samples.size())/rate);
}

QString Engine::trimEcho(const QString& text, double seconds){
    if(seconds>=4.)return text;
    auto lines=split(text);
    if(lines.size()!=2)return text;
    // Only exact repeats are interchangeable. Negation, qualifiers and numbers matter.
    if(lines[0].compare(lines[1],Qt::CaseInsensitive)==0)return lines[0];
    return text;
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
        else if(!line.contains(latin) || line.contains(singleLabel) || line.contains(link) || (line.size()>330 && !line.contains(' '))) translated=line;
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
            impl->cache.insert(keyPrefix+en,new QString(zh));
        }
    }
    return result;
}

Pairs Engine::translate(const QStringList& lines,bool draft) {
    // Protect immutable spans before inference and before Chinese punctuation normalization.
    // Numeric markers keep the surrounding sentence together during translation.
    static const QRegularExpression protectedSpan(
        R"((?:https?://|www\.)[^\s<>"'，。！？]+|)"
        R"([A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}|)"
        R"(\bv?\d+(?:\.\d+){2,}\b|\b\d{4}-\d{2}-\d{2}\b|)"
        R"((?:\+\d{1,3}[- ])?(?:\(\d{3}\)\s*|\d{3}-)\d{3}-\d{4}\b|)"
        R"([A-Z][A-Z0-9]*[-_.][A-Z0-9._-]+|[A-Za-z]+\d[A-Za-z0-9]*|C\+\+|C#|)"
        R"([+−-]?[$€£¥]\s*[+−-]?\d+(?:[,.]\d+)*|)"
        R"(\d+(?:\.\d+)?[–—-]\d+(?:\.\d+)?(?:\s*(?:km|kg|cm|mm|mi|m)\b)?|)"
        R"([+−-]?\d+(?:[,.]\d+)*(?:°[CF]|%)|[+−-]\d+(?:[,.]\d+)*|\b(?:USD|EUR|GBP)\b)");
    // Normalize a productive idiom rather than adding a translation of one test sentence.
    static const QRegularExpression enthusiasm(
        R"(\b(I|we)\s+(?:can't|cannot|can not|couldn't|could not)\s+(recommend|praise|thank|appreciate)\s+([^.!?;,\n]{1,100}?)\s+enough(?=[.!?;,\n]|$))",
        QRegularExpression::CaseInsensitiveOption);
    std::vector<QStringList> saved;
    QStringList masked;
    for(auto line:lines){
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
        QString replacement;
        QStringList values;
        qsizetype cursor=0;
        auto matches=protectedSpan.globalMatch(line);
        while(matches.hasNext()){
            auto match=matches.next();
            auto token=match.captured();
            while(!token.isEmpty() && QString(".,!?:;").contains(token.back()))token.chop(1);
            if(token.isEmpty())continue;
            replacement+=line.mid(cursor,match.capturedStart()-cursor);
            replacement+=QString::number(975310001+values.size());
            values<<token;
            cursor=match.capturedStart()+token.size();
        }
        replacement+=line.mid(cursor);
        masked<<replacement;saved.push_back(std::move(values));
    }
    auto translated=translatePlain(masked,draft);
    Pairs out;
    for(int i=0;i<lines.size();++i){
        QString text=translated.at(i).zh;
        if(saved[i].empty() && text==lines[i]){
            out.push_back({lines[i],text});
            continue;
        }
        bool valid=true;
        for(int j=0;j<saved[i].size();++j){
            auto marker=QString::number(975310001+j);
            QString pattern;
            for(auto c:marker){if(!pattern.isEmpty())pattern+="[\\s,，]*";pattern+=c;}
            QRegularExpression re(pattern);
            auto found=re.globalMatch(text);int count=0;
            while(found.hasNext()){found.next();++count;}
            if(count!=1){valid=false;break;}
            auto m=re.match(text);text.replace(m.capturedStart(),m.capturedLength(),saved[i][j]);
        }
        static const QRegularExpression numeric(R"([+−-]?\d+(?:[,.]\d+)*)");
        auto normalize=[](QString n){return n.remove(',').replace(QChar(0x2212),'-');};
        QStringList sourceValues,outputValues;
        auto numbers=numeric.globalMatch(lines[i]);
        while(numbers.hasNext())sourceValues<<normalize(numbers.next().captured());
        // English month names can legitimately become numeric months in Chinese.
        static const QStringList months={"January","February","March","April","May","June",
            "July","August","September","October","November","December"};
        static const QRegularExpression monthName("\\b("+months.join('|')+")\\s+(?=\\d)",QRegularExpression::CaseInsensitiveOption);
        auto namedMonths=monthName.globalMatch(lines[i].toLower());
        while(namedMonths.hasNext()){
            auto name=namedMonths.next().captured(1);
            name[0]=name[0].toUpper();
            sourceValues<<QString::number(months.indexOf(name)+1);
        }
        static const QRegularExpression groupSpace(R"((?<=\d)[ \x{00a0}](?=\d{3}(?:\D|$)))");
        auto outputs=numeric.globalMatch(text);
        while(outputs.hasNext())outputValues<<normalize(outputs.next().captured());
        std::sort(sourceValues.begin(),sourceValues.end());
        std::sort(outputValues.begin(),outputValues.end());
        if(sourceValues!=outputValues){
            outputValues.clear();
            auto compact=text;
            auto joined=numeric.globalMatch(compact.remove(groupSpace));
            while(joined.hasNext())outputValues<<normalize(joined.next().captured());
            std::sort(outputValues.begin(),outputValues.end());
            if(sourceValues!=outputValues)valid=false;
        }
        if(!valid)text="〔请核对原文〕"+lines[i];
        out.push_back({lines[i],text});
    }
    return out;
}

QString Engine::sentence(const QString& text,bool draft) {
    QString out;
    for(const auto& pair:translate(split(text),draft)) out+=pair.zh;
    return out;
}
}

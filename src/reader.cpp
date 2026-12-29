#include "reader.h"
#include <QRegularExpression>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>

namespace yiban {
using namespace winrt::Windows;
using namespace Graphics::Imaging;
using Media::Ocr::OcrEngine;
struct Reader::State {
    struct Apartment {
        Apartment(){winrt::init_apartment(winrt::apartment_type::multi_threaded);}
        ~Apartment(){winrt::uninit_apartment();}
    } apartment;
    OcrEngine engine=OcrEngine::TryCreateFromLanguage(Globalization::Language(L"en-US"));
};
Reader::Reader() try:state(std::make_unique<State>()){
    if(!state->engine) throw std::runtime_error("请在 Windows 语言选项中安装英语的光学字符识别组件。");
} catch(const winrt::hresult_error& e) {throw std::runtime_error(winrt::to_string(e.message()));}
Reader::~Reader()=default;

QString Reader::read(const QImage& original) try {
    if(original.isNull()) return {};
    QImage image=original;
    auto limit=std::min(3200u,OcrEngine::MaxImageDimension());
    double scale=std::min(2.25,double(limit)/std::max(image.width(),image.height()));
    if(scale>1.12 || scale<1)
        image=image.scaled(image.size()*scale,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    image=image.convertToFormat(QImage::Format_RGB32);
    Storage::Streams::DataWriter writer;
    writer.WriteBytes({image.constBits(),image.constBits()+image.sizeInBytes()});
    auto bitmap=SoftwareBitmap::CreateCopyFromBuffer(writer.DetachBuffer(),BitmapPixelFormat::Bgra8,
                                                    image.width(),image.height(),BitmapAlphaMode::Ignore);
    writer.Close();
    auto result=state->engine.RecognizeAsync(bitmap).get();
    bitmap.Close();
    QStringList groups;
    static const QRegularExpression end("[.!?:][”\")\\]]?$");
    float px=0,py=0,ph=1,pw=0;
    for(auto line:result.Lines()){
        auto s=QString::fromWCharArray(line.Text().c_str()).simplified();
        if(s.isEmpty() || !line.Words().Size()) continue;
        static const QRegularExpression meaningful("[A-Za-z0-9\\x{3400}-\\x{9fff}]");
        if(!s.contains(meaningful)) continue;
        float x=1e5f,y=1e5f,h=1,right=0;
        for(auto word:line.Words()){
            auto b=word.BoundingRect();
            x=std::min(x,b.X); y=std::min(y,b.Y);
            h=std::max(h,b.Height); right=std::max(right,b.X+b.Width);
        }
        float gap=y-py;
        if(!groups.empty() && s.front().isLetter() && s.size()>1 &&
           gap>.45*ph && gap<2.15*std::max(ph,h) && h>.74*ph && h<1.36*ph
           && std::abs(x-px)<std::max(ph*3,pw*.19f) && (pw>11*ph || s.front().isLower())
           && !(s.front().isUpper() && (pw<17*ph || gap>1.86*ph || h<ph*.87))
           && !groups.back().contains(end)) {
            if(groups.back().endsWith('-') && s.front().isLower()) groups.back().chop(1);
            else groups.back()+=' ';
            groups.back()+=s;
        } else groups<<s;
        px=x; py=y; ph=h; pw=right-x;
    }
    return groups.join('\n');
} catch(const winrt::hresult_error& e) {throw std::runtime_error(winrt::to_string(e.message()));}
}

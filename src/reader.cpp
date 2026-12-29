#include "reader.h"
#include <QRegularExpression>
#include <algorithm>
#include <vector>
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

namespace {
struct BoxLine {
    QString text;
    float x=0, y=0, right=0, h=1;
    float yc() const { return y + h * .5f; }
    float w() const { return right - x; }
};

QImage preprocessForOcr(QImage image) {
    // Only invert when the entire selected crop is predominantly dark-background text.
    const int stepX=std::max(1,image.width()/64);
    const int stepY=std::max(1,image.height()/64);
    double sum=0; int count=0;
    for(int y=0;y<image.height();y+=stepY){
        const QRgb* scan=reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for(int x=0;x<image.width();x+=stepX){
            QRgb px=scan[x];
            sum+=0.299*qRed(px)+0.587*qGreen(px)+0.114*qBlue(px);
            ++count;
        }
    }
    if(count>0 && (sum/count)<95.0){
        image.invertPixels(QImage::InvertRgb);
    }
    return image;
}

void mergeIntoGroups(QStringList& groups, const std::vector<BoxLine>& items) {
    static const QRegularExpression end("[.!?:][”\")\\]]?$");
    float px=0,py=0,ph=1,pw=0;
    bool hasPrev=false;
    for(const auto& item:items){
        const auto& s=item.text;
        float gap=item.y-py;
        if(hasPrev && s.front().isLetter() && s.size()>1 &&
           gap>.45f*ph && gap<2.15f*std::max(ph,item.h) && item.h>.74f*ph && item.h<1.36f*ph &&
           std::abs(item.x-px)<std::max(ph*3,pw*.19f) && (pw>11*ph || s.front().isLower()) &&
           !(s.front().isUpper() && (pw<17*ph || gap>1.86f*ph || item.h<ph*.87f)) &&
           !groups.back().contains(end)) {
            if(groups.back().endsWith('-') && s.front().isLower()) groups.back().chop(1);
            else groups.back()+=' ';
            groups.back()+=s;
        } else {
            groups<<s;
        }
        px=item.x; py=item.y; ph=item.h; pw=item.w();
        hasPrev=true;
    }
}
}

QString Reader::read(const QImage& original) try {
    if(original.isNull()) return {};
    QImage image=original;
    auto limit=std::min(3200u,OcrEngine::MaxImageDimension());
    double scale=std::min(2.25,double(limit)/std::max(image.width(),image.height()));
    if(scale>1.12 || scale<1)
        image=image.scaled(image.size()*scale,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    image=image.convertToFormat(QImage::Format_RGB32);
    image=preprocessForOcr(std::move(image));
    Storage::Streams::DataWriter writer;
    writer.WriteBytes({image.constBits(),image.constBits()+image.sizeInBytes()});
    auto bitmap=SoftwareBitmap::CreateCopyFromBuffer(writer.DetachBuffer(),BitmapPixelFormat::Bgra8,
                                                    image.width(),image.height(),BitmapAlphaMode::Ignore);
    writer.Close();
    auto result=state->engine.RecognizeAsync(bitmap).get();
    bitmap.Close();

    static const QRegularExpression meaningful("[A-Za-z0-9\\x{3400}-\\x{9fff}]");
    std::vector<BoxLine> lines;
    for(auto line:result.Lines()){
        auto s=QString::fromWCharArray(line.Text().c_str()).simplified();
        if(s.isEmpty() || !line.Words().Size() || !s.contains(meaningful)) continue;
        float x=1e5f,y=1e5f,h=1,right=0;
        for(auto word:line.Words()){
            auto b=word.BoundingRect();
            x=std::min(x,b.X); y=std::min(y,b.Y);
            h=std::max(h,b.Height); right=std::max(right,b.X+b.Width);
        }
        lines.push_back({s,x,y,right,h});
    }
    if(lines.empty()) return {};

    // Cluster OCR segments into visual horizontal rows, ordered top-to-bottom then left-to-right.
    std::sort(lines.begin(),lines.end(),[](const BoxLine& a,const BoxLine& b){
        return a.yc()<b.yc();
    });
    std::vector<std::vector<BoxLine>> rows;
    for(const auto& item:lines){
        if(!rows.empty()){
            float rowYc=0, rowH=1;
            for(const auto& r:rows.back()){rowYc+=r.yc();rowH=std::max(rowH,r.h);}
            rowYc/=float(rows.back().size());
            if(std::abs(item.yc()-rowYc)<0.65f*std::max(item.h,rowH)){
                rows.back().push_back(item);
                continue;
            }
        }
        rows.push_back({item});
    }
    for(auto& row:rows){
        std::sort(row.begin(),row.end(),[](const BoxLine& a,const BoxLine& b){return a.x<b.x;});
    }

    QStringList groups;
    size_t i=0;
    while(i<rows.size()){
        // Detect table runs (>=2 consecutive rows with >=3 cells each).
        if(rows[i].size()>=3){
            size_t j=i;
            while(j<rows.size() && rows[j].size()>=3) ++j;
            if(j-i>=2){
                for(size_t r=i;r<j;++r){
                    QStringList cells;
                    for(const auto& c:rows[r]) cells<<c.text;
                    groups<<cells.join(" | ");
                }
                i=j;
                continue;
            }
        }
        // Detect two-column blocks (>=2 consecutive rows with 2 separated columns).
        if(rows[i].size()==2){
            float midSplit=(rows[i][0].right+rows[i][1].x)*0.5f;
            float gap=rows[i][1].x-rows[i][0].right;
            float h=std::max(rows[i][0].h,rows[i][1].h);
            if(gap>2.2f*h){
                size_t j=i;
                std::vector<BoxLine> leftCol,rightCol;
                while(j<rows.size() && rows[j].size()==2 && rows[j][0].right<midSplit+h*1.5f && rows[j][1].x>midSplit-h*1.5f){
                    leftCol.push_back(rows[j][0]);
                    rightCol.push_back(rows[j][1]);
                    ++j;
                }
                if(j-i>=2){
                    // Keep short table-like pairs (label + price) row-by-row; serialize wrapped prose left-then-right.
                    const bool prose=(leftCol.size()>=2 && (leftCol[0].w()>14*h || rightCol[0].w()>14*h));
                    if(prose){
                        mergeIntoGroups(groups,leftCol);
                        mergeIntoGroups(groups,rightCol);
                    }else{
                        for(size_t r=0;r<leftCol.size();++r)
                            groups<<(leftCol[r].text+"  "+rightCol[r].text);
                    }
                    i=j;
                    continue;
                }
            }
        }
        // Single-row or unmatched row: keep cells left-to-right, merging consecutive prose lines.
        if(rows[i].size()==1){
            size_t j=i;
            std::vector<BoxLine> single;
            while(j<rows.size() && rows[j].size()==1){single.push_back(rows[j][0]);++j;}
            mergeIntoGroups(groups,single);
            i=j;
        }else{
            QStringList cells;
            for(const auto& c:rows[i]) cells<<c.text;
            groups<<cells.join(" | ");
            ++i;
        }
    }
    return groups.join('\n');
} catch(const winrt::hresult_error& e) {throw std::runtime_error(winrt::to_string(e.message()));}
}

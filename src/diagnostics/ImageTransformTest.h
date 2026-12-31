#pragma once
#include "workspace/PaperPersistence.h"
#include <limits>

inline int RunImageTransformTest()
{
    using namespace ImageGeometry;
    using namespace PaperPersistence;
    const Rect area{30,30,220,220};
    const auto fit=Fit(area,2.);
    if(std::abs(fit.w/fit.h-2.)>1e-8) return 11;
    const auto moved=Move(fit,area,{500.,500.});
    if(moved.x+moved.w>250.00001||moved.y+moved.h>250.00001) return 12;
    const auto start=Fit({60,70,100,100},2.);
    for(bool left:{false,true}) for(bool top:{false,true})
    {
        const auto r=Resize(start,area,{left?-80.:80.,top?-40.:40.},left,top);
        if(std::abs(r.w/r.h-2.)>1e-8||!ImageGeometry::Valid(Normalize(r,area))) return 13;
        const auto ax=left?r.x+r.w:r.x,ay=top?r.y+r.h:r.y;
        if(std::abs(ax-(left?start.x+start.w:start.x))>1e-7||
           std::abs(ay-(top?start.y+start.h:start.y))>1e-7) return 14;
    }
    Workspace ws;
    Record rec;rec.paragraphs={0};rec.imageFile=u"{abc}.png";
    rec.imageTransform=Normalize(start,area);ws.push_back(rec);
    Bytes bytes;Workspace decoded;
    if(!Encode(ws,bytes)||!Decode(bytes,decoded)||decoded[0]!=rec) return 15;
    // Synthesize one-record v7 payload by removing the newly appended fields.
    Bytes legacy=bytes;legacy.resize(legacy.size()-20);legacy[4]=7;
    Put32(legacy,Hash(legacy.data(),legacy.size()));
    if(!Decode(legacy,decoded)||!decoded[0].imageTransform.Automatic()||decoded[0].imageFile!=rec.imageFile) return 16;
    ws[0].imageBehindText=true;
    if(!Encode(ws,bytes)||!Decode(bytes,decoded)||decoded[0]!=ws[0]) return 18;
    ws[0].imageTransform.x=std::numeric_limits<float>::quiet_NaN();
    if(Encode(ws,bytes)) return 17;
    return 0;
}

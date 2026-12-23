#include "lettering.hpp"

#include <algorithm>
#include <cmath>

#ifdef __APPLE__
#include <CoreText/CoreText.h>
#else
#include <pango/pangocairo.h>
#endif

namespace lettering {
Beat beat(int count,float elapsed,float remaining) {
    if (count<=0 || remaining<=0) return {-1,0};
    // Appearances may span fractional seconds. Stabilize the pass count
    // against clock rounding without shortening the final letter.
    double seconds=double(elapsed)+remaining;
    double passes=std::max(1.0,std::round(std::round(seconds*1000)/(1250*count)));
    double pos=elapsed/seconds*passes*count;
    return {int(pos),float(pos-int(pos))};
}

// Use native grapheme boundaries to keep accents and joined characters together.
std::vector<std::string> splitLetters(const std::string& text) {
    std::vector<std::string> result;
    size_t start=0;
#ifdef __APPLE__
    auto str=CFStringCreateWithCString(nullptr,text.c_str(),kCFStringEncodingUTF8);
    for (CFIndex i=0; i<CFStringGetLength(str);) {
        auto range=CFStringGetRangeOfComposedCharactersAtIndex(str,i);
        CFIndex bytes=0;
        CFStringGetBytes(str,range,kCFStringEncodingUTF8,0,false,nullptr,0,&bytes);
        result.push_back(text.substr(start,bytes));
        start+=bytes;
        i+=range.length;
    }
    CFRelease(str);
#else
    int count=g_utf8_strlen(text.c_str(),-1);
    std::vector<PangoLogAttr> attrs(count+1);
    pango_get_log_attrs(text.c_str(),-1,-1,pango_language_get_default(),attrs.data(),count+1);
    const char* p=text.c_str();
    for (int i=1; i<=count; ++i) {
        p=g_utf8_next_char(p);
        if (!attrs[i].is_cursor_position) continue;
        size_t end=p-text.c_str();
        result.push_back(text.substr(start,end-start));
        start=end;
    }
#endif
    return result;
}

namespace {
// Split long notes at a nearby space. Never split a Unicode sequence.
std::vector<std::string> lines(const std::string& text,Effect effect) {
    if (effect==Effect::Plain) return {text};
    std::vector<size_t> offsets;
    for (size_t i=0; i<text.size(); ++i)
        if ((text[i]&192)!=128) offsets.push_back(i);
    if (offsets.size()<=22) return {text};
    int middle=int(offsets.size()/2);
    for (int d=0; d<=5; ++d) {
        for (int index : {middle+d,middle-d}) {
            auto pos=offsets[index];
            if (text[pos]==' ') return {text.substr(0,pos),text.substr(pos+1)};
        }
    }
    auto pos=offsets[middle];
    return {text.substr(0,pos),text.substr(pos)};
}

#ifdef __APPLE__
void drawLine(unsigned char* bytes,const std::string& text,Effect effect,float y,float maxHeight) {
    CFStringRef fontName=effect==Effect::Plain ? CFSTR("AvenirNext-DemiBold")
        : effect==Effect::Smoke ? CFSTR("Georgia-Italic") : CFSTR("Georgia-Bold");
    auto font=CTFontCreateWithName(fontName,160,nullptr);
    auto string=CFStringCreateWithCString(nullptr,text.c_str(),kCFStringEncodingUTF8);
    const void* keys[]={kCTFontAttributeName,kCTForegroundColorFromContextAttributeName};
    const void* values[]={font,kCFBooleanTrue};
    auto attrs=CFDictionaryCreate(nullptr,keys,values,2,&kCFTypeDictionaryKeyCallBacks,
                                  &kCFTypeDictionaryValueCallBacks);
    auto attributed=CFAttributedStringCreate(nullptr,string,attrs);
    auto line=CTLineCreateWithAttributedString(attributed);
    auto space=CGColorSpaceCreateDeviceGray();
    int w=maskWidth(effect);
    auto ctx=CGBitmapContextCreate(bytes,w,height,8,w,space,kCGImageAlphaNone);
    auto box=CTLineGetBoundsWithOptions(line,kCTLineBoundsUseGlyphPathBounds);
    if (box.size.width>0 && box.size.height>0) {
        double scale=std::min(1840.0/box.size.width,maxHeight/box.size.height);
        if (effect==Effect::Flames) scale=std::min({scale,1.65,360.0/box.size.width});
        CGContextTranslateCTM(ctx,w/2,height-y);
        CGContextScaleCTM(ctx,scale,scale);
        CGContextSetTextPosition(ctx,-CGRectGetMidX(box),-CGRectGetMidY(box));
        CGContextSetGrayFillColor(ctx,1,1);
        CTLineDraw(line,ctx);
    }
    CGContextRelease(ctx);
    CGColorSpaceRelease(space);
    CFRelease(line);
    CFRelease(attributed);
    CFRelease(attrs);
    CFRelease(string);
    CFRelease(font);
}
#else
void drawLine(unsigned char* bytes,const std::string& text,Effect effect,float y,float maxHeight) {
    int w=maskWidth(effect);
    auto surface=cairo_image_surface_create_for_data(bytes,CAIRO_FORMAT_A8,w,height,w);
    auto ctx=cairo_create(surface);
    auto layout=pango_cairo_create_layout(ctx);
    auto desc=pango_font_description_from_string(effect==Effect::Plain ? "DejaVu Sans Bold"
        : effect==Effect::Smoke ? "DejaVu Serif Italic" : "DejaVu Serif Bold");
    pango_font_description_set_absolute_size(desc,160*PANGO_SCALE);
    pango_layout_set_font_description(layout,desc);
    pango_layout_set_text(layout,text.c_str(),-1);
    PangoRectangle box{};
    pango_layout_get_pixel_extents(layout,&box,nullptr);
    if (box.width>0 && box.height>0) {
        double scale=std::min(1840.0/box.width,double(maxHeight)/box.height);
        if (effect==Effect::Flames) scale=std::min({scale,1.65,360.0/box.width});
        cairo_translate(ctx,w/2,y);
        cairo_scale(ctx,scale,scale);
        cairo_move_to(ctx,-box.x-box.width*0.5,-box.y-box.height*0.5);
        cairo_set_source_rgba(ctx,1,1,1,1);
        pango_cairo_show_layout(ctx,layout);
    }
    pango_font_description_free(desc);
    g_object_unref(layout);
    cairo_destroy(ctx);
    cairo_surface_flush(surface);
    cairo_surface_destroy(surface);
}
#endif
} // namespace

std::vector<unsigned char> rasterize(const std::string& text,Effect effect) {
    std::vector<unsigned char> bytes(maskWidth(effect)*height);
    auto rows=lines(text,effect);
    if (rows.size()==1) drawLine(bytes.data(),text,effect,height*0.5f,176);
    else {
        drawLine(bytes.data(),rows[0],effect,167,136);
        drawLine(bytes.data(),rows[1],effect,345,136);
    }
    return bytes;
}

Line line(const std::string& text,int size) {
    Line result;
    int pad=std::max(1,size/8);
    result.height=size*7/5;
    float baseline=result.height*0.72f;
#ifdef __APPLE__
    auto font=CTFontCreateWithName(CFSTR("AvenirNext-DemiBold"),size,nullptr);
    auto string=CFStringCreateWithCString(nullptr,text.c_str(),kCFStringEncodingUTF8);
    if (!string) string=CFSTR(""); // Not valid UTF-8
    const void* keys[]={kCTFontAttributeName,kCTForegroundColorFromContextAttributeName};
    const void* values[]={font,kCFBooleanTrue};
    auto attrs=CFDictionaryCreate(nullptr,keys,values,2,&kCFTypeDictionaryKeyCallBacks,
                                  &kCFTypeDictionaryValueCallBacks);
    auto attributed=CFAttributedStringCreate(nullptr,string,attrs);
    auto typeset=CTLineCreateWithAttributedString(attributed);
    result.width=int(std::ceil(CTLineGetTypographicBounds(typeset,nullptr,nullptr,nullptr)))+2*pad;
    result.mask.resize(size_t(result.width)*result.height);
    auto space=CGColorSpaceCreateDeviceGray();
    auto ctx=CGBitmapContextCreate(result.mask.data(),result.width,result.height,8,result.width,space,kCGImageAlphaNone);
    CGContextSetTextPosition(ctx,pad,result.height-baseline);
    CGContextSetGrayFillColor(ctx,1,1);
    CTLineDraw(typeset,ctx);
    CGContextRelease(ctx);
    CGColorSpaceRelease(space);
    CFRelease(typeset);
    CFRelease(attributed);
    CFRelease(attrs);
    CFRelease(string);
    CFRelease(font);
#else
    // Measure with a scratch surface, then draw at the final width.
    for (int pass=0; pass<2; ++pass) {
        int w=pass ? result.width : 1, stride=cairo_format_stride_for_width(CAIRO_FORMAT_A8,w);
        auto surface=cairo_image_surface_create(CAIRO_FORMAT_A8,w,result.height);
        auto ctx=cairo_create(surface);
        auto layout=pango_cairo_create_layout(ctx);
        auto desc=pango_font_description_from_string("DejaVu Sans Bold");
        pango_font_description_set_absolute_size(desc,size*PANGO_SCALE);
        pango_layout_set_font_description(layout,desc);
        pango_layout_set_text(layout,text.c_str(),-1);
        if (!pass) {
            PangoRectangle box{};
            pango_layout_get_pixel_extents(layout,nullptr,&box);
            result.width=box.width+2*pad;
        } else {
            cairo_move_to(ctx,pad,baseline-double(pango_layout_get_baseline(layout))/PANGO_SCALE);
            cairo_set_source_rgba(ctx,1,1,1,1);
            pango_cairo_show_layout(ctx,layout);
            cairo_surface_flush(surface);
            result.mask.resize(size_t(w)*result.height);
            auto* pixels=cairo_image_surface_get_data(surface);
            for (int y=0; y<result.height; ++y) std::copy_n(pixels+y*stride,w,result.mask.data()+y*w);
        }
        pango_font_description_free(desc);
        g_object_unref(layout);
        cairo_destroy(ctx);
        cairo_surface_destroy(surface);
    }
#endif
    return result;
}
} // namespace lettering

#ifndef EIDOLON_GLYPH_LOOKUP_H
#define EIDOLON_GLYPH_LOOKUP_H
#include <stddef.h>
#include "font_codepoints.h"
/* Valid unknown UTF-8 scalar -> one fallback glyph, invalid byte -> one
 * fallback and forward progress. Never read past the terminating NUL. */
static inline int glyph_index(const unsigned char **p){
    const unsigned char *start=*p;
    unsigned c=start[0],value=c,n=1;
    const int fallback='?'-32;
    if(!c)return fallback;
    *p=start+1;
    if(c>=32&&c<=126)return (int)c-32;
    if(c>=0xc2&&c<=0xdf){n=2;value=c&0x1f;}
    else if(c>=0xe0&&c<=0xef){n=3;value=c&0x0f;}
    else if(c>=0xf0&&c<=0xf4){n=4;value=c&0x07;}
    else return fallback;
    for(unsigned i=1;i<n;i++){
        unsigned next=start[i];
        if(next<0x80||next>0xbf)return fallback;
        value=(value<<6)|(next&0x3f);
    }
    if((n==3&&value<0x800)||(n==4&&value<0x10000)||
       (value>=0xd800&&value<=0xdfff)||value>0x10ffff)return fallback;
    *p=start+n;
    for(size_t i=95;i<FONT_CODEPOINT_COUNT;i++)if(value==font_codepoints[i])return (int)i;
    return fallback;
}
#endif

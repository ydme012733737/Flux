/* Live macOS input test: opens a tiny NSWindow through the real gfx_run_window
 * loop, posts NSEvents to this process's NSApplication queue, and checks that
 * the callback receives the expected Unicode characters, Enter and Cmd-Q.
 * This is a C-only optional GUI test; it does not use external automation. */
#include "gfx.h"
#include <CoreGraphics/CoreGraphics.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef void *id; typedef void *SEL;
extern id objc_getClass(const char *); extern SEL sel_registerName(const char *); extern void *objc_msgSend(void);
static id m0(id o,const char*s){typedef id(*F)(id,SEL);return ((F)(void*)objc_msgSend)(o,sel_registerName(s));}
static id m1(id o,const char*s,id a){typedef id(*F)(id,SEL,id);return ((F)(void*)objc_msgSend)(o,sel_registerName(s),a);}
static void vpost(id app,id ev){typedef void(*F)(id,SEL,id,bool);((F)(void*)objc_msgSend)(app,sel_registerName("postEvent:atStart:"),ev,false);}
static id key_event(uint16_t keycode, uint64_t flags, const char *utf8){
    CGEventRef cg=CGEventCreateKeyboardEvent(NULL,keycode,true);
    if(!cg) return NULL;
    if(utf8){
        UniChar chars[32]; size_t n=0;
        while(utf8[n] && n<32){ chars[n]=(UniChar)(unsigned char)utf8[n]; n++; }
        CGEventKeyboardSetUnicodeString(cg,n,chars);
    }
    CGEventSetFlags(cg,(CGEventFlags)flags);
    id event=m1(objc_getClass("NSEvent"),"eventWithCGEvent:",cg);
    CFRelease(cg); return event;
}
typedef struct {bool posted; int count; bool saw_quit; char chars[32]; int nchars;} Ctx;
static bool step(void *v,GfxCanvas*canvas,GfxKey key,bool has_key){
    (void)canvas; Ctx *ctx=v;
    if(!has_key){
        if(ctx->posted) return true;
        ctx->posted=true;
        id app=m0(objc_getClass("NSApplication"),"sharedApplication");
        const char *text="exempel 2";
        for(size_t i=0;text[i];i++){ char s[2]={text[i],0}; id ev=key_event(0,0,s); if(ev) vpost(app,ev); }
        id enter=key_event(36,0,NULL); if(enter) vpost(app,enter);
        id q=key_event(12,1ULL<<20,"q"); if(q) vpost(app,q);
        return true;
    }
    if(key.kind==GFX_KEY_CHAR && ctx->nchars<31){ctx->chars[ctx->nchars++]=(char)key.cp;}
    else if(key.kind==GFX_KEY_ENTER && ctx->nchars<31){ctx->chars[ctx->nchars++]='\n';}
    ctx->count++;
    if(key.kind==GFX_KEY_QUIT){ctx->saw_quit=true;return false;}
    return true;
}
int main(void){
    Ctx ctx={0}; int rc=gfx_run_window("Flux input self-test",640,420,step,&ctx); ctx.chars[ctx.nchars]=0;
    printf("GUI input test: rc=%d events=%d quit=%d text=[%s]\n",rc,ctx.count,ctx.saw_quit,ctx.chars);
    return (rc==0 && ctx.saw_quit && strcmp(ctx.chars,"exempel 2\n")==0)?0:1;
}

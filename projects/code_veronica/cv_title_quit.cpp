/* fork: a QUIT row under the title screen's main menu (LOAD GAME, NEW GAME, RANKING, HOW TO PLAY,
 * OPTIONS), US version. Confirming it closes the game, as "Quit to Windows" does in the OPTION menu.
 *
 * The main menu (all measured on the US EBOOT, NPUB30467):
 *  - its object is CV_TITLE_STATE-4 (0x00BAE5F8): +0x14 the pad index, +0xBC the cursor of menu 0
 *    (a byte), +0xBF its row count, +0xC2.. one "row usable" byte per row;
 *  - func_0002C830(menu, ...) moves the cursor (up 0x10 / down 0x40 in the pad's word +0x18, wrapping)
 *    and runs the confirmed row; menu 0 is the main menu;
 *  - func_0002BA10(cursor, count, alpha, fade) draws its rows: 32 units apart, from y=256 when there are
 *    five rows (208 otherwise), the row equal to the cursor highlighted (colour +0x34), the others 0x7F7F7F.
 *
 * QUIT is a row the game does not know about: while it is selected the game's cursor stays on a real row
 * (the last one) but is drawn with no row highlighted (cursor -1), every press goes to QUIT, and the label
 * is drawn by the port (rsx_ui_batch, the same 640x480 space as the game's sprites).
 * CV_TITLE_QUIT=0 turns it off. */
#include "ppu_recomp.h"
#include "cv_version.h"
#include "cv_enhanced_settings.h"
#include "../../libs/video/rsx_ui_batch.h"

#if defined(_WIN32) && defined(CV_REGION_US)
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

void cv_original_0002C830(ppu_context*);
void cv_original_0002BA10(ppu_context*);
void CV_FN_MENU_SOUND(ppu_context*);
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern "C" PPU_THREAD_LOCAL ppu_context* g_active_ctx;
extern "C" uint8_t* vm_base;
extern "C" uint32_t cellGcm_flip_submit_count(void);
extern "C" void cv_quit_to_windows(void);   /* launcher.cpp */

#include "cv_menu_text.h"

namespace {
constexpr uint32_t kMenu=CV_TITLE_STATE-4;
constexpr uint32_t kCursor=kMenu+0xBC, kCount=kMenu+0xBF, kPadIndex=kMenu+0x14;
constexpr uint32_t kPads=0x00BB3058u, kPadStride=60, kPadInput=0x18, kPadCopy=0x1C;
constexpr uint32_t kUp=0x10, kDown=0x40, kConfirm=0xC000, kCancel=0x2001;
constexpr float kRowStep=32.f;
/* func_0002BA10 reads its first row's y (a float) from 0x0002B9D4 with five rows (256), 0x0002B9D0 otherwise
 * (208). With five rows QUIT would land on y=416, over the text under the menu: the whole block is drawn one
 * row higher (the value is lowered around the original call, then put back). */
constexpr uint32_t kFirstRowYFive=0x0002B9D4u;
constexpr float kLift=kRowStep;

float read_float(uint32_t address) {uint32_t raw=vm_read32(address);float value;std::memcpy(&value,&raw,4);return value;}
void write_float(uint32_t address,float value) {uint32_t raw;std::memcpy(&raw,&value,4);vm_write32(address,raw);}

bool enabled() {
    static const bool on=[] {const char* e=std::getenv("CV_TITLE_QUIT");return !(e&&e[0]=='0');}();
    return on;
}
bool quit_selected=false;
/* A first confirm on QUIT arms it (prompt shown in place of the label), a second one quits, as in the
 * OPTION menu (cv_appearance_menu.cpp). Moving or cancelling disarms. */
bool quit_armed=false;
uint32_t last_frame=0;

// The selection only lives while the menu is on screen: a menu left and opened again starts on its own rows.
void forget_if_stale() {
    const uint32_t frame=cellGcm_flip_submit_count();
    if(frame-last_frame>30)quit_selected=quit_armed=false;
    last_frame=frame;
}

ppu_context call_context(const ppu_context* caller) {
    ppu_context work=*caller;
    work.gpr[1]-=0x400;
    vm_write64(work.gpr[1],caller->gpr[1]);
    work.gpr[2]=CV_TOC;
    return work;
}
struct GuestCallScope {
    ppu_context* previous=g_active_ctx;
    void (*previous_tail)(void*)=g_trampoline_fn;
    explicit GuestCallScope(ppu_context* work) {g_active_ctx=work;g_trampoline_fn=nullptr;}
    ~GuestCallScope() {g_active_ctx=previous;g_trampoline_fn=previous_tail;}
};
// The menu's own sounds: 2 moves the cursor, 3 confirms.
void sound(const ppu_context* caller,int id) {
    ppu_context work=call_context(caller);work.gpr[3]=0;work.gpr[4]=id;
    GuestCallScope scope(&work);
    CV_FN_MENU_SOUND(&work);
    while(g_trampoline_fn){auto next=g_trampoline_fn;g_trampoline_fn=nullptr;next(&work);}
}

const char* label() {
    if(cv_enhanced_language()==0)return "SAIR";
    const char* system=std::getenv("PS3_SYSTEM_LANGUAGE");
    return system&&std::strcmp(system,"2")==0?"QUITTER":"QUIT";
}
const char* confirm_prompt() {
    if(cv_enhanced_language()==0)return "PARA O WINDOWS? (CONFIRMAR)";
    const char* system=std::getenv("PS3_SYSTEM_LANGUAGE");
    return system&&std::strcmp(system,"2")==0?"VERS WINDOWS ? (CONFIRMER)":"TO WINDOWS? (CONFIRM)";
}
}

/* Input of the title menus. Menu 0 is the main one. */
void func_0002C830(ppu_context* ctx) {
    if(!enabled()||uint32_t(ctx->gpr[3])!=0) {cv_original_0002C830(ctx);return;}
    forget_if_stale();
    const uint32_t pad=kPads+kPadStride*std::min<uint32_t>(vm_read32(kPadIndex),6);
    const uint32_t input=vm_read32(pad+kPadInput);
    const int count=int(vm_read8(kCount));
    const int cursor=int(int8_t(vm_read8(kCursor)));
    const auto consume=[&]{vm_write32(pad+kPadInput,0);vm_write32(pad+kPadCopy,0);};
    if(count<=0||count>8) {quit_selected=quit_armed=false;cv_original_0002C830(ctx);return;}
    if(!quit_selected) {
        quit_armed=false;
        // Down from the last row, or up from the first one, lands on QUIT instead of wrapping.
        if(((input&kDown)&&cursor==count-1)||((input&kUp)&&cursor==0)) {
            quit_selected=true;
            if(input&kUp)vm_write8(kCursor,uint8_t(count-1));
            consume();sound(ctx,2);
        }
    } else if((input&kConfirm)&&!(input&kCancel)) {
        consume();sound(ctx,3);
        if(quit_armed) {quit_armed=false;cv_quit_to_windows();}
        else quit_armed=true;
    } else if(input&kUp) {
        quit_selected=quit_armed=false;vm_write8(kCursor,uint8_t(count-1));consume();sound(ctx,2);
    } else if(input&kDown) {
        quit_selected=quit_armed=false;vm_write8(kCursor,0);consume();sound(ctx,2);
    } else {
        // Cancel disarms the prompt first, then leaves QUIT; every other press does nothing on QUIT.
        if(input&kCancel) {if(quit_armed)quit_armed=false;else quit_selected=false;}
        consume();
    }
    cv_original_0002C830(ctx);
}

/* Rows of the main menu: the game's rows, then QUIT under them. */
void func_0002BA10(ppu_context* ctx) {
    if(!enabled()) {cv_original_0002BA10(ctx);return;}
    forget_if_stale();
    const int count=int(int32_t(ctx->gpr[4]));
    const bool fade=ctx->gpr[6]!=0;
    const double alpha_in=ctx->fpr[1];
    if(quit_selected)ctx->gpr[3]=uint64_t(int64_t(-1));   // no game row highlighted
    const bool lift=count==5;
    const float first_row=lift?read_float(kFirstRowYFive):208.f;
    if(lift)write_float(kFirstRowYFive,first_row-kLift);
    cv_original_0002BA10(ctx);
    if(lift)write_float(kFirstRowYFive,first_row);
    if(count<=0||count>8)return;
    int alpha=fade?int(std::lround(alpha_in)):255;
    alpha=std::clamp(alpha,0,255);
    if(!alpha) {rsx_d3d12_set_ui_quads(nullptr,0);return;}
    const float top=(lift?first_row-kLift:first_row)+kRowStep*float(count);
    const uint32_t rgb=quit_selected?0xFFFFFFu:0xBEBEBEu;
    cv_menu_text::TextBatch batch;
    // Rasterised 4x finer than the 640x480 UI space so it stays sharp once stretched to the window.
    batch.text(quit_armed?confirm_prompt():label(),320.f,top-2.f,(uint32_t(alpha)<<24)|rgb,1.1f,true,576.f,4);
    rsx_d3d12_set_ui_quads(batch.quads.data(),uint32_t(batch.quads.size()));
}
#endif

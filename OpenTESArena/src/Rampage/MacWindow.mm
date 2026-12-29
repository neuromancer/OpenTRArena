#include "MacWindow.h"

#import <AppKit/NSWindow.h>
#include "SDL.h"
#include "SDL_syswm.h"

bool Rampage::preferImmediateWindowPresentation(SDL_Window *window)
{
    // Waiting for vertical refresh in a composited MoltenVK window can cause uneven frame pacing.
    const Uint32 flags = SDL_GetWindowFlags(window);
    if (!(flags & SDL_WINDOW_VULKAN) || (flags & SDL_WINDOW_FULLSCREEN)) return false;

    // The green window button can enter a fullscreen Space without setting SDL_WINDOW_FULLSCREEN.
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    return SDL_GetWindowWMInfo(window, &info) == SDL_TRUE && info.subsystem == SDL_SYSWM_COCOA &&
           (info.info.cocoa.window.styleMask & NSWindowStyleMaskFullScreen) == 0;
}

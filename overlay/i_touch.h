// Touchscreen controls for SRB2Kart on Android.
#ifndef __I_TOUCH_H__
#define __I_TOUCH_H__

#include "../doomdef.h"

#ifdef TOUCH_UI
#include "SDL.h"
void Touch_HandleFingerEvent(SDL_Renderer *renderer, const SDL_TouchFingerEvent *f, Uint32 type);
void Touch_Draw(SDL_Renderer *renderer);
void Touch_TextInputEvent(const char *text);   // typed characters (SDL_TEXTINPUT)
SDL_bool Touch_SuppressKey(int key);           // true = ignore this SDL key event
void Touch_EnterEditor(void);                  // opens the button layout editor
void Touch_ArmTextInput(void);                 // the player chose to type into a menu field
#endif

#endif

// The RmlUi view of the in-game co-op lobby, see lobby_rml.h.

#ifdef USE_NETWORKING

#include "lobby_rml.h"

#include "port/coop/game/ship_model.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include <RmlUi/Core.h>

#ifndef COOP_LOBBY_RML_HEADLESS
#include <imgui.h>
#include <libultraship/libultraship.h>
#include "libultraship/src/Context.h"
#include "window/Window.h"
#include "window/gui/Gui.h"
#include "port/coop/game/ship_color.h"
#include "port/coop/ui/menu_window.h"
#endif

using namespace Rml;

namespace {

// The game's screen units. The document is laid out in the N64 screen's 320x240 and scaled to the game image.
constexpr int kLobbyWidth = 320;
constexpr int kLobbyHeight = 240;

// Font8x8 Basic (Daniel Hepper, public domain; IBM PC 8x8 glyphs). Row bytes top to bottom, bit 0 leftmost.
const unsigned char kFont8x8[96][8] = {
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, { 0x18, 0x3C, 0x3C, 0x18, 0x18, 0x00, 0x18, 0x00 },
    { 0x36, 0x36, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, { 0x36, 0x36, 0x7F, 0x36, 0x7F, 0x36, 0x36, 0x00 },
    { 0x0C, 0x3E, 0x03, 0x1E, 0x30, 0x1F, 0x0C, 0x00 }, { 0x00, 0x63, 0x33, 0x18, 0x0C, 0x66, 0x63, 0x00 },
    { 0x1C, 0x36, 0x1C, 0x6E, 0x3B, 0x33, 0x6E, 0x00 }, { 0x06, 0x06, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00 },
    { 0x18, 0x0C, 0x06, 0x06, 0x06, 0x0C, 0x18, 0x00 }, { 0x06, 0x0C, 0x18, 0x18, 0x18, 0x0C, 0x06, 0x00 },
    { 0x00, 0x66, 0x3C, 0xFF, 0x3C, 0x66, 0x00, 0x00 }, { 0x00, 0x0C, 0x0C, 0x3F, 0x0C, 0x0C, 0x00, 0x00 },
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C, 0x06 }, { 0x00, 0x00, 0x00, 0x3F, 0x00, 0x00, 0x00, 0x00 },
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C, 0x00 }, { 0x60, 0x30, 0x18, 0x0C, 0x06, 0x03, 0x01, 0x00 },
    { 0x3E, 0x63, 0x73, 0x7B, 0x6F, 0x67, 0x3E, 0x00 }, { 0x0C, 0x0E, 0x0C, 0x0C, 0x0C, 0x0C, 0x3F, 0x00 },
    { 0x1E, 0x33, 0x30, 0x1C, 0x06, 0x33, 0x3F, 0x00 }, { 0x1E, 0x33, 0x30, 0x1C, 0x30, 0x33, 0x1E, 0x00 },
    { 0x38, 0x3C, 0x36, 0x33, 0x7F, 0x30, 0x78, 0x00 }, { 0x3F, 0x03, 0x1F, 0x30, 0x30, 0x33, 0x1E, 0x00 },
    { 0x1C, 0x06, 0x03, 0x1F, 0x33, 0x33, 0x1E, 0x00 }, { 0x3F, 0x33, 0x30, 0x18, 0x0C, 0x0C, 0x0C, 0x00 },
    { 0x1E, 0x33, 0x33, 0x1E, 0x33, 0x33, 0x1E, 0x00 }, { 0x1E, 0x33, 0x33, 0x3E, 0x30, 0x18, 0x0E, 0x00 },
    { 0x00, 0x0C, 0x0C, 0x00, 0x00, 0x0C, 0x0C, 0x00 }, { 0x00, 0x0C, 0x0C, 0x00, 0x00, 0x0C, 0x0C, 0x06 },
    { 0x18, 0x0C, 0x06, 0x03, 0x06, 0x0C, 0x18, 0x00 }, { 0x00, 0x00, 0x3F, 0x00, 0x00, 0x3F, 0x00, 0x00 },
    { 0x06, 0x0C, 0x18, 0x30, 0x18, 0x0C, 0x06, 0x00 }, { 0x1E, 0x33, 0x30, 0x18, 0x0C, 0x00, 0x0C, 0x00 },
    { 0x3E, 0x63, 0x7B, 0x7B, 0x7B, 0x03, 0x1E, 0x00 }, { 0x0C, 0x1E, 0x33, 0x33, 0x3F, 0x33, 0x33, 0x00 },
    { 0x3F, 0x66, 0x66, 0x3E, 0x66, 0x66, 0x3F, 0x00 }, { 0x3C, 0x66, 0x03, 0x03, 0x03, 0x66, 0x3C, 0x00 },
    { 0x1F, 0x36, 0x66, 0x66, 0x66, 0x36, 0x1F, 0x00 }, { 0x7F, 0x46, 0x16, 0x1E, 0x16, 0x46, 0x7F, 0x00 },
    { 0x7F, 0x46, 0x16, 0x1E, 0x16, 0x06, 0x0F, 0x00 }, { 0x3C, 0x66, 0x03, 0x03, 0x73, 0x66, 0x7C, 0x00 },
    { 0x33, 0x33, 0x33, 0x3F, 0x33, 0x33, 0x33, 0x00 }, { 0x1E, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x1E, 0x00 },
    { 0x78, 0x30, 0x30, 0x30, 0x33, 0x33, 0x1E, 0x00 }, { 0x67, 0x66, 0x36, 0x1E, 0x36, 0x66, 0x67, 0x00 },
    { 0x0F, 0x06, 0x06, 0x06, 0x46, 0x66, 0x7F, 0x00 }, { 0x63, 0x77, 0x7F, 0x7F, 0x6B, 0x63, 0x63, 0x00 },
    { 0x63, 0x67, 0x6F, 0x7B, 0x73, 0x63, 0x63, 0x00 }, { 0x1C, 0x36, 0x63, 0x63, 0x63, 0x36, 0x1C, 0x00 },
    { 0x3F, 0x66, 0x66, 0x3E, 0x06, 0x06, 0x0F, 0x00 }, { 0x1E, 0x33, 0x33, 0x33, 0x3B, 0x1E, 0x38, 0x00 },
    { 0x3F, 0x66, 0x66, 0x3E, 0x36, 0x66, 0x67, 0x00 }, { 0x1E, 0x33, 0x07, 0x0E, 0x38, 0x33, 0x1E, 0x00 },
    { 0x3F, 0x2D, 0x0C, 0x0C, 0x0C, 0x0C, 0x1E, 0x00 }, { 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x3F, 0x00 },
    { 0x33, 0x33, 0x33, 0x33, 0x33, 0x1E, 0x0C, 0x00 }, { 0x63, 0x63, 0x63, 0x6B, 0x7F, 0x77, 0x63, 0x00 },
    { 0x63, 0x63, 0x36, 0x1C, 0x1C, 0x36, 0x63, 0x00 }, { 0x33, 0x33, 0x33, 0x1E, 0x0C, 0x0C, 0x1E, 0x00 },
    { 0x7F, 0x63, 0x31, 0x18, 0x4C, 0x66, 0x7F, 0x00 }, { 0x1E, 0x06, 0x06, 0x06, 0x06, 0x06, 0x1E, 0x00 },
    { 0x03, 0x06, 0x0C, 0x18, 0x30, 0x60, 0x40, 0x00 }, { 0x1E, 0x18, 0x18, 0x18, 0x18, 0x18, 0x1E, 0x00 },
    { 0x08, 0x1C, 0x36, 0x63, 0x00, 0x00, 0x00, 0x00 }, { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF },
    { 0x0C, 0x0C, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00 }, { 0x00, 0x00, 0x1E, 0x30, 0x3E, 0x33, 0x6E, 0x00 },
    { 0x07, 0x06, 0x06, 0x3E, 0x66, 0x66, 0x3B, 0x00 }, { 0x00, 0x00, 0x1E, 0x33, 0x03, 0x33, 0x1E, 0x00 },
    { 0x38, 0x30, 0x30, 0x3E, 0x33, 0x33, 0x6E, 0x00 }, { 0x00, 0x00, 0x1E, 0x33, 0x3F, 0x03, 0x1E, 0x00 },
    { 0x1C, 0x36, 0x06, 0x0F, 0x06, 0x06, 0x0F, 0x00 }, { 0x00, 0x00, 0x6E, 0x33, 0x33, 0x3E, 0x30, 0x1F },
    { 0x07, 0x06, 0x36, 0x6E, 0x66, 0x66, 0x67, 0x00 }, { 0x0C, 0x00, 0x0E, 0x0C, 0x0C, 0x0C, 0x1E, 0x00 },
    { 0x30, 0x00, 0x30, 0x30, 0x30, 0x33, 0x33, 0x1E }, { 0x07, 0x06, 0x66, 0x36, 0x1E, 0x36, 0x67, 0x00 },
    { 0x0E, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x1E, 0x00 }, { 0x00, 0x00, 0x33, 0x7F, 0x7F, 0x6B, 0x63, 0x00 },
    { 0x00, 0x00, 0x1F, 0x33, 0x33, 0x33, 0x33, 0x00 }, { 0x00, 0x00, 0x1E, 0x33, 0x33, 0x33, 0x1E, 0x00 },
    { 0x00, 0x00, 0x3B, 0x66, 0x66, 0x3E, 0x06, 0x0F }, { 0x00, 0x00, 0x6E, 0x33, 0x33, 0x3E, 0x30, 0x78 },
    { 0x00, 0x00, 0x3B, 0x6E, 0x66, 0x06, 0x0F, 0x00 }, { 0x00, 0x00, 0x3E, 0x03, 0x1E, 0x30, 0x1F, 0x00 },
    { 0x08, 0x0C, 0x3E, 0x0C, 0x0C, 0x2C, 0x18, 0x00 }, { 0x00, 0x00, 0x33, 0x33, 0x33, 0x33, 0x6E, 0x00 },
    { 0x00, 0x00, 0x33, 0x33, 0x33, 0x1E, 0x0C, 0x00 }, { 0x00, 0x00, 0x63, 0x6B, 0x7F, 0x7F, 0x36, 0x00 },
    { 0x00, 0x00, 0x63, 0x36, 0x1C, 0x36, 0x63, 0x00 }, { 0x00, 0x00, 0x33, 0x33, 0x33, 0x3E, 0x30, 0x1F },
    { 0x00, 0x00, 0x3F, 0x19, 0x0C, 0x26, 0x3F, 0x00 }, { 0x38, 0x0C, 0x0C, 0x07, 0x0C, 0x0C, 0x38, 0x00 },
    { 0x18, 0x18, 0x18, 0x00, 0x18, 0x18, 0x18, 0x00 }, { 0x07, 0x0C, 0x0C, 0x38, 0x0C, 0x0C, 0x07, 0x00 },
    { 0x6E, 0x3B, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },
};

const char kLobbyRml[] = R"RML(
<rml>
<head>
<style>
* { box-sizing: border-box; }
div { display: block; }
body { margin: 0; padding: 0; width: 320px; height: 240px; font-family: "Lobby"; font-size: 8px; color: #EAF2FF; background-color: #050D20; }
#screen { position: relative; width: 320px; height: 240px; overflow: hidden; background-color: #050D20; }
.star { position: absolute; width: 1px; height: 1px; background-color: #DDEBFF; }
.star-b { width: 2px; height: 2px; background-color: #8FB8FF; }
.star-c { background-color: #FFE7A8; }
.star-1 { left: 14px; top: 38px; }
.star-2 { left: 296px; top: 44px; }
.star-3 { left: 42px; top: 18px; }
.star-4 { left: 276px; top: 16px; }
.star-5 { left: 4px; top: 96px; }
.star-6 { left: 313px; top: 112px; }
.star-7 { left: 6px; top: 164px; }
.star-8 { left: 310px; top: 186px; }
.star-9 { left: 20px; top: 224px; }
.star-10 { left: 290px; top: 228px; }
.star-11 { left: 152px; top: 8px; }
.star-12 { left: 180px; top: 12px; }
.star-13 { left: 28px; top: 56px; }
.star-14 { left: 302px; top: 70px; }
.star-15 { left: 54px; top: 198px; }
.star-16 { left: 262px; top: 204px; }
.star-17 { left: 12px; top: 128px; }
.star-18 { left: 304px; top: 144px; }
.star.tw-a { background-color: #FFFFFF; }
.star.tw-b { background-color: #5F7FB8; }
.star.tw-c { background-color: #FFD34E; }
#glow { position: absolute; left: 222px; top: 190px; width: 124px; height: 124px; border-radius: 62px; background-color: #0D2B57; opacity: 0.5; }
#frame { position: absolute; left: 2px; top: 2px; right: 2px; bottom: 2px; border: 1px solid #6F521C; border-radius: 3px; }
.corner { position: absolute; width: 8px; height: 8px; border-style: solid; border-color: #FFD34E; border-width: 0; }
.tl { left: -1px; top: -1px; border-left-width: 2px; border-top-width: 2px; }
.tr { right: -1px; top: -1px; border-right-width: 2px; border-top-width: 2px; }
.bl { left: -1px; bottom: -1px; border-left-width: 2px; border-bottom-width: 2px; }
.br { right: -1px; bottom: -1px; border-right-width: 2px; border-bottom-width: 2px; }
#header { position: absolute; left: 3px; right: 3px; top: 1px; height: 19px; background-color: #0A2148; border-bottom: 2px solid #C9962E; }
#header-accent-l { position: absolute; left: 6px; top: 6px; width: 4px; height: 8px; background-color: #E24A3B; }
#header-accent-r { position: absolute; right: 6px; top: 6px; width: 4px; height: 8px; background-color: #E24A3B; }
#title { position: absolute; left: 16px; right: 16px; top: 1px; text-align: center; font-size: 16px; line-height: 16px; color: #FFD34E; }
#content { position: absolute; left: 8px; right: 8px; top: 21px; bottom: 42px; background-color: #081A36; border: 1px solid #2C5B97; border-radius: 4px; padding: 0 5px; }
#status { color: #B8D8F2; line-height: 9px; margin: 0; }
#players { background-color: #051226; border: 1px solid #1F477C; border-radius: 2px; padding: 0 4px; margin: 0 0 1px 0; }
.player { line-height: 10px; height: 10px; overflow: hidden; color: #EAF2FF; }
.pic { display: inline-block; width: 10px; height: 10px; margin-right: 3px; vertical-align: top; line-height: 0; font-size: 0; background-color: transparent; }
.pic-line { display: block; width: 10px; height: 1px; line-height: 0; font-size: 0; white-space: nowrap; }
.pic-px { display: inline-block; width: 1px; height: 1px; vertical-align: top; }
.swatch { display: inline-block; width: 7px; height: 7px; margin-right: 4px; border: 1px solid #EAF2FF; border-radius: 1px; }
.ship-preview { display: inline-block; width: 52px; height: 36px; margin-right: 4px; vertical-align: middle; line-height: 0; font-size: 0; background-color: transparent; }
.ship-line { display: block; width: 52px; height: 4px; line-height: 0; font-size: 0; white-space: nowrap; }
.ship-px { display: inline-block; width: 4px; height: 4px; vertical-align: top; }
.ship-preview .ship-px-body { background-color: #BECADA; }
.ship-preview .ship-px-dark { background-color: #748298; }
.ship-preview .ship-px-glass { background-color: #0A2148; }
.ship-preview .ship-px-empty { background-color: transparent; }
#rows { margin: 0 0 1px 0; line-height: 0; }
.row { line-height: 8px; height: 8px; padding: 0 5px; margin: 0; color: #EAF2FF; background-color: #0C2447; border-left: 2px solid #2A6BA8; border-radius: 2px; }
.row.ship { height: 36px; line-height: 35px; }
.row.ship.compact { height: 8px; line-height: 8px; }
.row.ship-model.preview { height: 36px; line-height: 35px; }
.row.choice { display: inline-block; margin: 0 2px 0 0; vertical-align: top; }
.row:hover { background-color: #17417A; color: #FFFFFF; }
.row.current { color: #7CFFB0; border-left-color: #46E16E; }
.row.ship { color: #8EE6FF; border-left-color: #2A9FD8; }
.row.selected { background-color: #F4B62C; color: #07142B; border-left: 3px solid #FFF0A8; padding: 0 4px; }
.row.current.selected { background-color: #57D889; color: #041226; border-left-color: #EAFFF2; }
.row.disabled { color: #7483A0; background-color: #09142A; border-left-color: #243858; }
.row.selected.disabled { background-color: #6E5B2A; color: #E8D9AC; border-left: 3px solid #C9A64A; padding: 0 4px; }
.row.selected.pulse { background-color: #FFE27A; border-left-color: #FFFFFF; }
.row.selected.pulse.disabled { background-color: #80692F; color: #FFF6D8; border-left-color: #FFFFFF; }
/* A split-screen pair adds the P2 Ship row: the block gaps and the rules and message line heights (9 to 8 px) give up 8 px so
   8 rows and the 10 px player pictures still fit 240 px. */
#content.pair #players, #content.pair #rules, #content.pair #rows { margin-bottom: 0; }
#content.pair #rules, #content.pair #message { line-height: 8px; }
#rules { color: #9FE1FF; line-height: 9px; margin: 0 0 1px 0; padding-left: 5px; border-left: 2px solid #C9962E; }
#hint { color: #FFB454; line-height: 9px; margin: 0; }
#message { color: #FF8E7A; line-height: 9px; }
#footer { position: absolute; left: 8px; right: 8px; bottom: 2px; text-align: center; line-height: 9px; padding-top: 1px; border-top: 1px solid #244A7E; }
#build { white-space: nowrap; }
#log { color: #7CFFB0; line-height: 9px; height: 9px; white-space: nowrap; overflow: hidden; }
#chat { color: #FFE7A8; line-height: 9px; }
#countdown { position: absolute; left: 13px; right: 13px; top: 104px; text-align: center; font-size: 16px; line-height: 16px; color: #FFD34E; background-color: #071A38; border: 1px solid #FFD34E; border-radius: 3px; padding: 0; }
#version { color: #FFD34E; line-height: 9px; }
#update { color: #7F98BC; line-height: 9px; margin-left: 6px; }
#radio { color: #FFB454; line-height: 9px; height: 9px; white-space: nowrap; overflow: hidden; }
#controls { color: #9FE1FF; line-height: 9px; }
.hidden { display: none; }
</style>
</head>
<body>
<div id="screen">
  <div id="star-1" class="star star-1"></div>
  <div id="star-2" class="star star-b star-2"></div>
  <div id="star-3" class="star star-c star-3"></div>
  <div id="star-4" class="star star-4"></div>
  <div id="star-5" class="star star-b star-5"></div>
  <div id="star-6" class="star star-6"></div>
  <div id="star-7" class="star star-c star-7"></div>
  <div id="star-8" class="star star-b star-8"></div>
  <div id="star-9" class="star star-9"></div>
  <div id="star-10" class="star star-c star-10"></div>
  <div id="star-11" class="star star-11"></div>
  <div id="star-12" class="star star-b star-12"></div>
  <div id="star-13" class="star star-c star-13"></div>
  <div id="star-14" class="star star-14"></div>
  <div id="star-15" class="star star-b star-15"></div>
  <div id="star-16" class="star star-16"></div>
  <div id="star-17" class="star star-c star-17"></div>
  <div id="star-18" class="star star-b star-18"></div>
  <div id="glow"></div>
  <div id="frame">
    <div class="corner tl"></div>
    <div class="corner tr"></div>
    <div class="corner bl"></div>
    <div class="corner br"></div>
  </div>
  <div id="header">
    <div id="header-accent-l"></div>
    <div id="header-accent-r"></div>
    <div id="title">CO-OP LOBBY</div>
  </div>
  <div id="content">
    <div id="status"></div>
    <div id="players">
      <div id="player-0" class="player"><span id="pic-0" class="pic hidden"></span><span id="swatch-0" class="swatch"></span><span id="player-text-0"></span></div>
      <div id="player-1" class="player"><span id="pic-1" class="pic hidden"></span><span id="swatch-1" class="swatch"></span><span id="player-text-1"></span></div>
      <div id="player-2" class="player"><span id="pic-2" class="pic hidden"></span><span id="swatch-2" class="swatch"></span><span id="player-text-2"></span></div>
      <div id="player-3" class="player"><span id="pic-3" class="pic hidden"></span><span id="swatch-3" class="swatch"></span><span id="player-text-3"></span></div>
    </div>
    <div id="rules" class="hidden"></div>
    <div id="rows">
      <div id="row-0" class="row"></div>
      <div id="row-1" class="row"></div>
      <div id="row-2" class="row"></div>
      <div id="row-3" class="row"></div>
      <div id="row-4" class="row"></div>
      <div id="row-5" class="row"></div>
      <div id="row-6" class="row"></div>
      <div id="row-7" class="row"></div>
    </div>
    <div id="hint"></div>
    <div id="message"></div>
  </div>
  <div id="countdown" class="hidden"></div>
  <div id="footer">
    <div id="build"><span id="version" class="hidden"></span><span id="update" class="hidden"></span></div>
    <div id="radio" class="hidden"></div>
    <div id="log" class="hidden"></div>
    <div id="chat" class="hidden"></div>
    <div id="controls"></div>
  </div>
</div>
</body>
</rml>
)RML";

struct LobbyFace {
    int scale;
    FontMetrics metrics;
};

LobbyFace sFaces[4] = {
    { 1, { 8, 7.0f, 1.0f, 10.0f, 5.0f, 1.0f, 1.0f, false } },
    { 2, { 16, 14.0f, 2.0f, 20.0f, 10.0f, 2.0f, 2.0f, false } },
    { 3, { 24, 21.0f, 3.0f, 30.0f, 15.0f, 3.0f, 3.0f, false } },
    { 4, { 32, 28.0f, 4.0f, 40.0f, 20.0f, 4.0f, 4.0f, false } },
};

LobbyFace* FaceFromHandle(FontFaceHandle handle) {
    if (handle == 0) {
        return &sFaces[0];
    }
    return reinterpret_cast<LobbyFace*>(handle);
}

Character FontChar(Character c) {
    if ((c >= (Character) ' ') && (c < (Character) 0x7F)) {
        return c;
    }
    return (Character) '?';
}

// The advance of the game's small font (lobby.c GlyphWidth), so the lobby's own line wrap still fits.
int GlyphAdvance(Character c) {
    switch ((int) c) {
        case '!':
        case ':':
        case 'I':
            return 4;
        case '-':
            return 6;
        case '0':
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '8':
        case '9':
            return 9;
        default:
            return 8;
    }
}

class LobbyFontEngine : public FontEngineInterface {
  public:
    void Initialize() override {
    }
    void Shutdown() override {
    }
    bool LoadFontFace(const String& /*file_name*/, int /*face_index*/, bool /*fallback_face*/,
                      Style::FontWeight /*weight*/) override {
        return false;
    }
    bool LoadFontFace(Span<const byte> /*data*/, int /*face_index*/, const String& family, Style::FontStyle /*style*/,
                      Style::FontWeight /*weight*/, bool /*fallback_face*/) override {
        return family == "rmlui-debugger-font";
    }
    FontFaceHandle GetFontFaceHandle(const String& /*family*/, Style::FontStyle /*style*/, Style::FontWeight /*weight*/,
                                     int size) override {
        int scale = (size + 4) / 8;

        if (scale < 1) {
            scale = 1;
        }
        if (scale > 4) {
            scale = 4;
        }
        return reinterpret_cast<FontFaceHandle>(&sFaces[scale - 1]);
    }
    FontEffectsHandle PrepareFontEffects(FontFaceHandle /*handle*/, const FontEffectList& /*font_effects*/) override {
        return 0;
    }
    const FontMetrics& GetFontMetrics(FontFaceHandle handle) override {
        return FaceFromHandle(handle)->metrics;
    }
    int GetStringWidth(FontFaceHandle handle, StringView string,
                       const TextShapingContext& /*text_shaping_context*/,
                       Character /*prior_character*/) override {
        const int scale = FaceFromHandle(handle)->scale;
        int width = 0;

        for (auto it = StringIteratorU8(string); it; ++it) {
            width += GlyphAdvance(FontChar(*it)) * scale;
        }
        return width;
    }
    int GenerateString(RenderManager& /*render_manager*/, FontFaceHandle face_handle,
                       FontEffectsHandle /*font_effects_handle*/, StringView string, Vector2f position,
                       ColourbPremultiplied colour, float /*opacity*/,
                       const TextShapingContext& /*text_shaping_context*/, TexturedMeshList& mesh_list) override {
        LobbyFace* face = FaceFromHandle(face_handle);
        const int scale = face->scale;
        int pen = 0;

        mesh_list.resize(1);
        mesh_list[0].texture = Texture();
        Mesh& mesh = mesh_list[0].mesh;
        mesh = Mesh();
        mesh.vertices.reserve(string.size() * scale * scale * 8);
        mesh.indices.reserve(string.size() * scale * scale * 12);

        const Vector2f origin = position.Round();

        for (auto it = StringIteratorU8(string); it; ++it) {
            Character c = FontChar(*it);
            const unsigned char* rows = kFont8x8[(int) c - 32];
            const int advance = GlyphAdvance(c);
            const int xShift = (advance == 4) ? -1 : 0;

            for (int row = 0; row < 8; row++) {
                const unsigned char bits = rows[row];

                for (int col = 0; col < 8; col++) {
                    const int drawCol = col + xShift;

                    if (((bits & (1u << col)) == 0) || (drawCol < 0) || (drawCol >= advance)) {
                        continue;
                    }
                    const float x = origin.x + (float) (pen + drawCol * scale);
                    const float y = origin.y + (float) ((row - 7) * scale);
                    const float x1 = x + (float) scale;
                    const float y1 = y + (float) scale;
                    const int base = (int) mesh.vertices.size();

                    mesh.vertices.push_back({ Vector2f(x, y), colour, Vector2f(0.0f, 0.0f) });
                    mesh.vertices.push_back({ Vector2f(x1, y), colour, Vector2f(0.0f, 0.0f) });
                    mesh.vertices.push_back({ Vector2f(x1, y1), colour, Vector2f(0.0f, 0.0f) });
                    mesh.vertices.push_back({ Vector2f(x, y1), colour, Vector2f(0.0f, 0.0f) });
                    mesh.indices.push_back(base);
                    mesh.indices.push_back(base + 1);
                    mesh.indices.push_back(base + 2);
                    mesh.indices.push_back(base);
                    mesh.indices.push_back(base + 2);
                    mesh.indices.push_back(base + 3);
                }
            }
            pen += advance * scale;
        }
        return pen;
    }
    int GetVersion(FontFaceHandle /*handle*/) override {
        return 0;
    }
    void ReleaseFontResources() override {
    }
};

struct CompiledGeometry {
    std::vector<Vertex> vertices;
    std::vector<int> indices;
};

class LobbyRenderInterface : public RenderInterface {
  public:
    void SetDrawContext(
#ifndef COOP_LOBBY_RML_HEADLESS
        ImDrawList* drawList, ImTextureID fontTexture, ImVec2 whiteUv
#else
        void* drawList, int fontTexture, Vector2f whiteUv
#endif
    ) {
#ifndef COOP_LOBBY_RML_HEADLESS
        sDrawList = drawList;
        sFontTexture = fontTexture;
        sWhiteUv = whiteUv;
#else
        (void) drawList;
        (void) fontTexture;
        (void) whiteUv;
#endif
    }
    void SetImage(float x, float y, float w, float h) {
        image_x = x;
        image_y = y;
        image_w = w;
        image_h = h;
        sClipEnabled = false;
    }

    CompiledGeometryHandle CompileGeometry(Span<const Vertex> vertices, Span<const int> indices) override {
        if (vertices.empty() || indices.empty()) {
            return 0;
        }
        CompiledGeometry* geometry = new CompiledGeometry;

        geometry->vertices.assign(vertices.begin(), vertices.end());
        geometry->indices.assign(indices.begin(), indices.end());
        return reinterpret_cast<CompiledGeometryHandle>(geometry);
    }

    void RenderGeometry(CompiledGeometryHandle geometryHandle, Vector2f translation,
                        TextureHandle /*texture*/) override {
        CompiledGeometry* geometry = reinterpret_cast<CompiledGeometry*>(geometryHandle);
        if ((geometry == nullptr) || geometry->indices.empty()) {
            return;
        }
#ifndef COOP_LOBBY_RML_HEADLESS
        if (sDrawList == nullptr) {
            return;
        }
        if ((image_w <= 0.0f) || (image_h <= 0.0f)) {
            return;
        }
        const float sx = image_w / (float) kLobbyWidth;
        const float sy = image_h / (float) kLobbyHeight;
        float left = (float) kLobbyWidth;
        float top = (float) kLobbyHeight;
        float right = 0.0f;
        float bottom = 0.0f;

        if (sClipEnabled) {
            left = (clip_left < 0.0f) ? 0.0f : clip_left;
            top = (clip_top < 0.0f) ? 0.0f : clip_top;
            right = (clip_right > (float) kLobbyWidth) ? (float) kLobbyWidth : clip_right;
            bottom = (clip_bottom > (float) kLobbyHeight) ? (float) kLobbyHeight : clip_bottom;
        } else {
            left = 0.0f;
            top = 0.0f;
            right = (float) kLobbyWidth;
            bottom = (float) kLobbyHeight;
        }
        if ((right <= left) || (bottom <= top)) {
            return;
        }
        const ImVec2 clipMin(image_x + left * sx, image_y + top * sy);
        const ImVec2 clipMax(image_x + right * sx, image_y + bottom * sy);
        const int vertexCount = (int) geometry->vertices.size();
        const int indexCount = (int) geometry->indices.size();

        sDrawList->PushTextureID(sFontTexture);
        sDrawList->PushClipRect(clipMin, clipMax, true);
        sDrawList->PrimReserve(indexCount, vertexCount);
        const unsigned int baseIndex = sDrawList->_VtxCurrentIdx;

        for (const Vertex& vertex : geometry->vertices) {
            const ImVec2 pos(image_x + (vertex.position.x + translation.x) * sx,
                             image_y + (vertex.position.y + translation.y) * sy);
            const Colourb colour = vertex.colour.ToNonPremultiplied();
            const ImU32 packed = IM_COL32(colour.red, colour.green, colour.blue, colour.alpha);

            sDrawList->PrimWriteVtx(pos, sWhiteUv, packed);
        }
        for (int index : geometry->indices) {
            sDrawList->PrimWriteIdx((ImDrawIdx) (baseIndex + (unsigned) index));
        }
        sDrawList->PopClipRect();
        sDrawList->PopTextureID();
#else
        (void) translation;
#endif
    }

    void ReleaseGeometry(CompiledGeometryHandle geometryHandle) override {
        delete reinterpret_cast<CompiledGeometry*>(geometryHandle);
    }
    TextureHandle LoadTexture(Vector2i& dimensions, const String& /*source*/) override {
        dimensions = Vector2i(0, 0);
        return 0;
    }
    TextureHandle GenerateTexture(Span<const byte> /*source*/, Vector2i /*dimensions*/) override {
        return 0;
    }
    void ReleaseTexture(TextureHandle /*texture*/) override {
    }
    void EnableScissorRegion(bool enable) override {
        sClipEnabled = enable;
    }
    void SetScissorRegion(Rectanglei region) override {
        clip_left = (float) region.Left();
        clip_top = (float) region.Top();
        clip_right = (float) region.Right();
        clip_bottom = (float) region.Bottom();
        if (!sClipEnabled) {
            sClipEnabled = true;
        }
    }

  private:
    bool sClipEnabled = false;
    float clip_left = 0.0f;
    float clip_top = 0.0f;
    float clip_right = (float) kLobbyWidth;
    float clip_bottom = (float) kLobbyHeight;
    float image_x = 0.0f;
    float image_y = 0.0f;
    float image_w = 0.0f;
    float image_h = 0.0f;
#ifndef COOP_LOBBY_RML_HEADLESS
    ImDrawList* sDrawList = nullptr;
    ImTextureID sFontTexture = 0;
    ImVec2 sWhiteUv = ImVec2(0.0f, 0.0f);
#endif
};

LobbyFontEngine sFontEngine;
LobbyRenderInterface sRenderInterface;

Context* sContext = nullptr;
ElementDocument* sDocument = nullptr;
CoopLobbyRmlAction sAction = nullptr;
bool sRmlInitialised = false;
bool sActive = false;
bool sDocumentShown = false;
bool sMouseIn = false;
bool sMouseDown = false;

void ReleaseRmlMouse() {
    if (sContext == nullptr) {
        sMouseIn = false;
        sMouseDown = false;
        return;
    }
    if (sMouseIn) {
        sContext->ProcessMouseLeave();
        sMouseIn = false;
    }
    if (sMouseDown) {
        sMouseDown = false;
        sContext->ProcessMouseButtonUp(0, 0);
    }
}

Element* sContentEl = nullptr;
Element* sTitleEl = nullptr;
Element* sStatusEl = nullptr;
Element* sPlayersEl = nullptr;
Element* sHintEl = nullptr;
Element* sMessageEl = nullptr;
Element* sVersionEl = nullptr;
Element* sUpdateEl = nullptr;
Element* sRadioEl = nullptr;
Element* sControlsEl = nullptr;
Element* sPlayerEls[COOP_SESSION_PLAYERS] = {};
Element* sSwatchEls[COOP_SESSION_PLAYERS] = {};
Element* sPlayerTextEls[COOP_SESSION_PLAYERS] = {};
Element* sPicEls[COOP_SESSION_PLAYERS] = {};
Element* sRowEls[COOP_LOBBY_ROWS] = {};
Element* sRowsEl = nullptr;
Element* sRulesEl = nullptr;
Element* sLogEl = nullptr;
Element* sChatEl = nullptr;
Element* sCountdownEl = nullptr;
int sCountdownTop = -1; // the countdown banner's last top in px, or -1 before it is placed

// The lobby's 18 background stars: where they start, their animated positions and their elements.
constexpr int kStarCount = 18;
const int kStarX[kStarCount] = { 14, 296, 42, 276, 4, 313, 6, 310, 20, 290, 152, 180, 28, 302, 54, 262, 12, 304 };
const int kStarY[kStarCount] = { 38, 44, 18, 16, 96, 112, 164, 186, 224, 228, 8, 12, 56, 70, 198, 204, 128, 144 };
Element* sStarEls[kStarCount] = {};
int sStarLastX[kStarCount] = {};
uint32_t sAnimFrame = 0; // frames the lobby has shown; drives the star twinkle, the drift and the row pulse

class RowListener : public EventListener {
  public:
    RowListener() : row_index(0) {
    }
    void SetRow(int32_t row) {
        row_index = row;
    }
    void ProcessEvent(Event& event) override {
        if ((event == EventId::Click) && (sAction != nullptr)) {
            sAction(row_index);
        }
    }

  private:
    int32_t row_index;
};

RowListener sRowListenerStorage[COOP_LOBBY_ROWS];

void SetText(Element* element, const char* text) {
    if ((element != nullptr) && (String(text != nullptr ? text : "") != element->GetInnerRML())) {
        element->SetInnerRML(text != nullptr ? text : "");
    }
}

void ResolveLobbyColors(uint8_t scheme, uint8_t accent, const uint8_t custom[3], const uint8_t accentCustom[3],
                        uint8_t primary[3], uint8_t accentRgb[3]) {
    CoopShipColor_SchemeRgb(scheme, custom, primary);
    if (accent == COOP_SHIP_ACCENT_MATCH) {
        memcpy(accentRgb, primary, 3);
    } else if (accent == COOP_SHIP_ACCENT_CUSTOM) {
        CoopShipColor_SchemeRgb(COOP_SHIP_SCHEME_CUSTOM, accentCustom, accentRgb);
    } else if ((accent >= 1) && (accent <= COOP_SHIP_SCHEME_PRESETS)) {
        CoopShipColor_SchemeRgb((uint8_t) (accent - 1), custom, accentRgb);
    } else {
        CoopShipColor_SchemeRgb(COOP_SHIP_SCHEME_DEFAULT, custom, accentRgb);
    }
}

void AppendPixel(String& markup, const char* cls, const uint8_t* rgb) {
    char span[96];

    if (rgb != nullptr) {
        snprintf(span, sizeof(span), "<span class=\"ship-px %s\" style=\"background-color: #%02X%02X%02X;\"></span>", cls,
                 rgb[0], rgb[1], rgb[2]);
    } else {
        snprintf(span, sizeof(span), "<span class=\"ship-px %s\"></span>", cls);
    }
    markup += span;
}

// A small front-view Arwing in 4 x 4 pixel blocks (52 x 36) from ship_color.c: grey hull, dark cockpit and the scheme color only
// on the trim. It sits inside the Ship color row before the color name, so the player sees the chosen look before the
// level starts. The trim and accent pixels carry their RGB inline, so Custom colors and the accent choice show too.
void AppendShipPreview(String& markup, int scheme, const uint8_t primary[3], const uint8_t accentRgb[3]) {
    char head[64];

    snprintf(head, sizeof(head), "<span class=\"ship-preview ship-preview-%d\">", scheme);
    markup += head;
    for (int row = 0; row < COOP_SHIP_PREVIEW_H; row++) {
        markup += "<span class=\"ship-line\">";
        for (int col = 0; col < COOP_SHIP_PREVIEW_W; col++) {
            switch (CoopShipPreview_At(col, row)) {
                case COOP_SHIP_PX_BODY:
                    AppendPixel(markup, "ship-px-body", nullptr);
                    break;
                case COOP_SHIP_PX_DARK:
                    AppendPixel(markup, "ship-px-dark", nullptr);
                    break;
                case COOP_SHIP_PX_GLASS:
                    AppendPixel(markup, "ship-px-glass", nullptr);
                    break;
                case COOP_SHIP_PX_TRIM:
                    AppendPixel(markup, "ship-px-trim", primary);
                    break;
                case COOP_SHIP_PX_ACCENT:
                    AppendPixel(markup, "ship-px-accent", accentRgb);
                    break;
                default:
                    AppendPixel(markup, "ship-px-empty", nullptr);
                    break;
            }
        }
        markup += "</span>";
    }
    markup += "</span>";
}

// A chosen ship model's own picture in the same 4 x 4 pixel blocks (52 x 36) from ship_model.c: 13 x 9 cells in the
// ship's own hull colors, each hull pixel with its RGB inline, so every ship reads as itself and not as a painted Arwing.
void AppendModelPreview(String& markup, int model) {
    char head[64];

    snprintf(head, sizeof(head), "<span class=\"ship-preview ship-preview-m%d\">", model);
    markup += head;
    for (int row = 0; row < COOP_SHIP_MODEL_PREVIEW_H; row++) {
        markup += "<span class=\"ship-line\">";
        for (int col = 0; col < COOP_SHIP_MODEL_PREVIEW_W; col++) {
            uint8_t rgb[3];

            if (CoopShipModelPreview_Rgb((uint8_t) model, col, row, rgb)) {
                char span[96];

                snprintf(span, sizeof(span),
                         "<span class=\"ship-px\" style=\"background-color: #%02X%02X%02X;\"></span>", rgb[0],
                         rgb[1], rgb[2]);
                markup += span;
            } else {
                AppendPixel(markup, "ship-px-empty", nullptr);
            }
        }
        markup += "</span>";
    }
    markup += "</span>";
}

void SetHidden(Element* element, bool hidden);

// A player's 10 x 10 picture: one block per sampled pixel, each with its RGB. Rebuilt only when the picture changes.
void AppendPicture(String& markup, const uint8_t* rgb) {
    for (int row = 0; row < COOP_LOBBY_PIC; row++) {
        markup += "<span class=\"pic-line\">";
        for (int col = 0; col < COOP_LOBBY_PIC; col++) {
            char px[96];
            const uint8_t* at = rgb + (row * COOP_LOBBY_PIC + col) * 3;

            snprintf(px, sizeof(px), "<span class=\"pic-px\" style=\"background-color: #%02X%02X%02X;\"></span>", at[0],
                     at[1], at[2]);
            markup += px;
        }
        markup += "</span>";
    }
}

uint32_t sPicSig[COOP_SESSION_PLAYERS] = {};
bool sPicShown[COOP_SESSION_PLAYERS] = {};
String sPicMarkup[COOP_SESSION_PLAYERS];

// Fills one player line's picture from the view, hidden when the player has none.
void SyncPicture(int32_t line, const CoopLobbyView* view) {
    Element* picEl = sPicEls[line];

    if (picEl == nullptr) {
        return;
    }
    if (!view->hasPicture[line]) {
        if (sPicShown[line]) {
            sPicShown[line] = false;
            sPicSig[line] = 0;
            sPicMarkup[line].clear();
            picEl->SetInnerRML("");
        }
        SetHidden(picEl, true);
        return;
    }
    uint32_t sig = 2166136261u;

    for (int i = 0; i < COOP_LOBBY_PIC * COOP_LOBBY_PIC * 3; i++) {
        sig = (sig ^ view->pictures[line][i]) * 16777619u;
    }
    if (!sPicShown[line] || (sig != sPicSig[line])) {
        sPicShown[line] = true;
        sPicSig[line] = sig;
        sPicMarkup[line].clear();
        AppendPicture(sPicMarkup[line], view->pictures[line]);
        picEl->SetInnerRML(sPicMarkup[line]);
    }
    SetHidden(picEl, false);
}

// The starfield: a slow drift to the left and a twinkle that cycles the brightness of each star every few frames.
void AnimateStars(void) {
    for (int i = 0; i < kStarCount; i++) {
        Element* star = sStarEls[i];
        char value[24];
        int x;

        if (star == nullptr) {
            continue;
        }
        const uint32_t phase = ((sAnimFrame / 6u) + (uint32_t) i) % 3u;

        star->SetClass("tw-a", phase == 1u);
        star->SetClass("tw-b", phase == 2u);
        x = ((kStarX[i] - (int) ((sAnimFrame / 3u) % (uint32_t) kLobbyWidth)) + kLobbyWidth) % kLobbyWidth;
        if (x != sStarLastX[i]) {
            sStarLastX[i] = x;
            snprintf(value, sizeof(value), "%dpx", x);
            star->SetProperty("left", value);
        }
    }
}

// The markup is built only when the colors or the label change; SyncView calls this every frame.
String sShipRowMarkup;
char sShipRowLabel[COOP_LOBBY_LINE_SIZE];
int32_t sShipRowScheme = -1;
int32_t sShipRowAccent = -1;
uint8_t sShipRowPrimary[3];
uint8_t sShipRowAccentRgb[3];

// The chosen ship model's row markup (picture and name), rebuilt only when the model or the label changes.
String sModelRowMarkup;
char sModelRowLabel[COOP_LOBBY_LINE_SIZE];
int32_t sModelRowModel = -1;

void SetRowLabel(Element* element, const CoopLobbyRow* row, const CoopLobbyView* view) {
    if (element == nullptr) {
        return;
    }
    if (row->kind == COOP_LOBBY_ROW_SHIP_MODEL) {
        const int32_t model = view->shipModel;
        const bool shown = (model > COOP_SHIP_MODEL_ARWING) && (model < COOP_SHIP_MODEL_COUNT);

        if (!shown) {
            sModelRowLabel[0] = '\0';
            sModelRowModel = -1;
            sModelRowMarkup.clear();
            SetText(element, row->label);
            return;
        }
        if ((sModelRowModel != model) || (strcmp(sModelRowLabel, row->label) != 0)) {
            sModelRowMarkup.clear();
            AppendModelPreview(sModelRowMarkup, (int) model);
            sModelRowMarkup += row->label;
            snprintf(sModelRowLabel, sizeof(sModelRowLabel), "%s", row->label);
            sModelRowModel = model;
        }
        if (sModelRowMarkup != element->GetInnerRML()) {
            element->SetInnerRML(sModelRowMarkup);
        }
        return;
    }
    if (row->kind == COOP_LOBBY_ROW_SHIP) {
        // The lobby shows one ship picture: a chosen game ship has its own in the Ship row (above), so this row's
        // Arwing color preview only shows while the Arwing is the chosen ship.
        if ((view->shipModel > COOP_SHIP_MODEL_ARWING) && (view->shipModel < COOP_SHIP_MODEL_COUNT)) {
            SetText(element, row->label);
            return;
        }
        const uint8_t scheme = (view->shipScheme < COOP_SHIP_SCHEME_COUNT) ? view->shipScheme : COOP_SHIP_SCHEME_DEFAULT;
        const uint8_t accent = (view->shipAccent < COOP_SHIP_ACCENT_COUNT) ? view->shipAccent : COOP_SHIP_ACCENT_MATCH;
        uint8_t primary[3];
        uint8_t accentRgb[3];

        ResolveLobbyColors(scheme, accent, view->shipCustom, view->shipAccentCustom, primary, accentRgb);
        if ((sShipRowScheme != (int32_t) scheme) || (sShipRowAccent != (int32_t) accent) ||
            (memcmp(sShipRowPrimary, primary, 3) != 0) || (memcmp(sShipRowAccentRgb, accentRgb, 3) != 0) ||
            (strcmp(sShipRowLabel, row->label) != 0)) {
            sShipRowMarkup.clear();
            AppendShipPreview(sShipRowMarkup, (int) scheme, primary, accentRgb);
            sShipRowMarkup += row->label;
            snprintf(sShipRowLabel, sizeof(sShipRowLabel), "%s", row->label);
            sShipRowScheme = (int32_t) scheme;
            sShipRowAccent = (int32_t) accent;
            memcpy(sShipRowPrimary, primary, 3);
            memcpy(sShipRowAccentRgb, accentRgb, 3);
        }
        if (sShipRowMarkup != element->GetInnerRML()) {
            element->SetInnerRML(sShipRowMarkup);
        }
    } else {
        SetText(element, row->label);
    }
}

void SetHidden(Element* element, bool hidden) {
    if (element != nullptr) {
        element->SetClass("hidden", hidden);
    }
}

void SetLines(Element* element, const char lines[][COOP_LOBBY_LINE_SIZE], int32_t lineCount, bool hideWhenEmpty) {
    String text;

    if (element == nullptr) {
        return;
    }
    for (int32_t i = 0; i < lineCount; i++) {
        if (i > 0) {
            text += "<br/>";
        }
        text += lines[i];
    }
    if (String(text) != element->GetInnerRML()) {
        element->SetInnerRML(text);
    }
    SetHidden(element, hideWhenEmpty && (lineCount == 0));
}

void SyncView(const CoopLobbyView* view) {
    if (sDocument == nullptr) {
        return;
    }
    sAnimFrame++;
    SetText(sTitleEl, view->title);
    SetLines(sStatusEl, view->status, view->statusLines, true);
    SetHidden(sPlayersEl, view->playerLines == 0);
    for (int32_t i = 0; i < COOP_SESSION_PLAYERS; i++) {
        Element* playerEl = sPlayerEls[i];
        Element* swatchEl = sSwatchEls[i];

        if (i >= view->playerLines) {
            SetHidden(playerEl, true);
            continue;
        }
        SetHidden(playerEl, false);
        SetText(sPlayerTextEls[i], view->players[i]);
        {
            int scheme = (int) view->ships[i];
            char css[16];
            const uint8_t accentChoice = (view->shipsAccent[i] < COOP_SHIP_ACCENT_COUNT) ? view->shipsAccent[i]
                                                                                      : COOP_SHIP_ACCENT_MATCH;
            uint8_t primary[3];
            uint8_t accentRgb[3];

            if ((scheme < 0) || (scheme >= COOP_SHIP_SCHEME_COUNT)) {
                scheme = COOP_SHIP_SCHEME_DEFAULT;
            }
            ResolveLobbyColors((uint8_t) scheme, accentChoice, view->shipsCustom[i], view->shipsAccentCustom[i],
                               primary, accentRgb);
            snprintf(css, sizeof(css), "#%02X%02X%02X", primary[0], primary[1], primary[2]);
            if (swatchEl != nullptr) {
                swatchEl->SetProperty("background-color", css);
            }
            if (sPlayerTextEls[i] != nullptr) {
                sPlayerTextEls[i]->SetProperty("color", css);
            }
        }
        SyncPicture(i, view);
    }
    SetLines(sRulesEl, view->rules, view->ruleLines, true);
    for (int32_t i = 0; i < COOP_LOBBY_ROWS; i++) {
        Element* rowEl = sRowEls[i];

        if ((i >= view->rowCount) || (rowEl == nullptr)) {
            SetHidden(rowEl, true);
            continue;
        }
        const CoopLobbyRow* row = &view->rows[i];

        SetHidden(rowEl, false);
        SetRowLabel(rowEl, row, view);
        rowEl->SetClass("selected", i == view->selected);
        // A slow pulse (about 2 Hz at 60 frames a second): a fast blink of a row this wide is hard on the eyes.
        rowEl->SetClass("pulse", (i == view->selected) && (((sAnimFrame / 16u) & 1u) != 0));
        rowEl->SetClass("current", row->current);
        rowEl->SetClass("disabled", !row->enabled);
        const bool modelShown = (view->shipModel > COOP_SHIP_MODEL_ARWING) && (view->shipModel < COOP_SHIP_MODEL_COUNT);

        rowEl->SetClass("ship", row->kind == COOP_LOBBY_ROW_SHIP);
        rowEl->SetClass("compact", (row->kind == COOP_LOBBY_ROW_SHIP) && modelShown);
        rowEl->SetClass("ship-model", (row->kind == COOP_LOBBY_ROW_SHIP_MODEL) || (row->kind == COOP_LOBBY_ROW_SHIP_MODEL2));
        rowEl->SetClass("preview", (row->kind == COOP_LOBBY_ROW_SHIP_MODEL) && modelShown);
        rowEl->SetClass("choice", row->kind == COOP_LOBBY_ROW_CHOICE);
    }
    if (sContentEl != nullptr) {
        sContentEl->SetClass("pair", view->shipPair);
    }
    SetLines(sHintEl, view->hint, view->hintLines, true);
    SetLines(sMessageEl, view->message, view->messageLines, true);
    {
        // One notice line in the footer: the event line, else the private radio line, else the build and update line.
        const bool hasLog = view->log[0] != '\0';
        const bool hasRadio = !hasLog && (view->radio[0] != '\0');
        const bool hasBuild = !hasLog && !hasRadio;

        SetText(sLogEl, view->log);
        SetHidden(sLogEl, !hasLog);
        SetText(sRadioEl, view->radio);
        SetHidden(sRadioEl, !hasRadio);
        SetText(sVersionEl, view->version);
        SetHidden(sVersionEl, !hasBuild || (view->version[0] == '\0'));
        SetText(sUpdateEl, view->updateHint);
        SetHidden(sUpdateEl, !hasBuild || (view->updateHint[0] == '\0'));
    }
    SetText(sChatEl, view->chat);
    SetHidden(sChatEl, view->chat[0] == '\0');
    if (view->countdown != 0) {
        char text[32];

        snprintf(text, sizeof(text), "STARTING IN %u...", (unsigned) view->countdown);
        SetText(sCountdownEl, text);
        if (sRowsEl != nullptr) {
            // The banner sits right under the rows and covers the hint and message lines whole: it never cuts a row of
            // text in half, whatever the number of players, rule lines or rows.
            int top = (int) (sRowsEl->GetAbsoluteOffset(Rml::BoxArea::Border).y + sRowsEl->GetOffsetHeight() + 1.5f);

            if (top != sCountdownTop) {
                char value[24];

                sCountdownTop = top;
                snprintf(value, sizeof(value), "%dpx", top);
                sCountdownEl->SetProperty("top", value);
            }
        }
    }
    SetHidden(sCountdownEl, view->countdown == 0);
    AnimateStars();
    if (sControlsEl != nullptr) {
        const bool modelSelected = (view->selected >= 0) && (view->selected < view->rowCount) &&
                                   ((view->rows[view->selected].kind == COOP_LOBBY_ROW_SHIP_MODEL) ||
                                    (view->rows[view->selected].kind == COOP_LOBBY_ROW_SHIP_MODEL2));
        const bool shipSelected = (view->selected >= 0) && (view->selected < view->rowCount) &&
                                  (view->rows[view->selected].kind == COOP_LOBBY_ROW_SHIP);
        const bool choiceSelected = (view->selected >= 0) && (view->selected < view->rowCount) &&
                                    ((view->rows[view->selected].kind == COOP_LOBBY_ROW_MODE) ||
                                     (view->rows[view->selected].kind == COOP_LOBBY_ROW_LEVEL));
        String controls = modelSelected ? "LEFT RIGHT CHANGE SHIP  A NEXT"
                          : shipSelected ? "LEFT RIGHT CHANGE COLOR  A NEXT"
                                         : (choiceSelected ? "LEFT RIGHT CHANGE  A NEXT" : "UP DOWN MOVE");

        controls += "<br/>";
        controls += view->host ? "A SELECT  START GO" : "A SELECT";
        if (String(controls) != sControlsEl->GetInnerRML()) {
            sControlsEl->SetInnerRML(controls);
        }
    }
}

bool CacheElements() {
    sContentEl = sDocument->GetElementById("content");
    sTitleEl = sDocument->GetElementById("title");
    sStatusEl = sDocument->GetElementById("status");
    sPlayersEl = sDocument->GetElementById("players");
    sHintEl = sDocument->GetElementById("hint");
    sMessageEl = sDocument->GetElementById("message");
    sVersionEl = sDocument->GetElementById("version");
    sUpdateEl = sDocument->GetElementById("update");
    sRadioEl = sDocument->GetElementById("radio");
    sControlsEl = sDocument->GetElementById("controls");
    sRulesEl = sDocument->GetElementById("rules");
    sRowsEl = sDocument->GetElementById("rows");
    sLogEl = sDocument->GetElementById("log");
    sChatEl = sDocument->GetElementById("chat");
    sCountdownEl = sDocument->GetElementById("countdown");
    sCountdownTop = -1;
    if ((sContentEl == nullptr) || (sTitleEl == nullptr) || (sStatusEl == nullptr) || (sPlayersEl == nullptr) ||
        (sHintEl == nullptr) || (sMessageEl == nullptr) || (sVersionEl == nullptr) ||
        (sUpdateEl == nullptr) || (sRadioEl == nullptr) || (sControlsEl == nullptr) || (sRulesEl == nullptr) ||
        (sRowsEl == nullptr) || (sLogEl == nullptr) || (sChatEl == nullptr) || (sCountdownEl == nullptr)) {
        return false;
    }
    for (int32_t i = 0; i < kStarCount; i++) {
        char id[32];

        snprintf(id, sizeof(id), "star-%d", (int) i + 1);
        sStarEls[i] = sDocument->GetElementById(id);
        sStarLastX[i] = kStarX[i];
        if (sStarEls[i] == nullptr) {
            return false;
        }
    }
    for (int32_t i = 0; i < COOP_SESSION_PLAYERS; i++) {
        char id[32];

        snprintf(id, sizeof(id), "player-%d", (int) i);
        sPlayerEls[i] = sDocument->GetElementById(id);
        snprintf(id, sizeof(id), "swatch-%d", (int) i);
        sSwatchEls[i] = sDocument->GetElementById(id);
        snprintf(id, sizeof(id), "player-text-%d", (int) i);
        sPlayerTextEls[i] = sDocument->GetElementById(id);
        snprintf(id, sizeof(id), "pic-%d", (int) i);
        sPicEls[i] = sDocument->GetElementById(id);
        if ((sPlayerEls[i] == nullptr) || (sSwatchEls[i] == nullptr) || (sPlayerTextEls[i] == nullptr) ||
            (sPicEls[i] == nullptr)) {
            return false;
        }
    }
    for (int32_t i = 0; i < COOP_LOBBY_ROWS; i++) {
        char id[32];

        snprintf(id, sizeof(id), "row-%d", (int) i);
        sRowEls[i] = sDocument->GetElementById(id);
        if (sRowEls[i] == nullptr) {
            return false;
        }
        sRowListenerStorage[i].SetRow(i);
        sRowEls[i]->AddEventListener(EventId::Click, &sRowListenerStorage[i]);
    }
    return true;
}

#ifndef COOP_LOBBY_RML_HEADLESS
// The game image rectangle and draw list for the current frame, set by GameDraw before context->Render().
// Fullscreen mouse capture hides the cursor; the lobby needs the pointer for row clicks.
void UpdateLobbyMouseCapture(bool active) {
    static bool sWasActive = false;
    std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();
    std::shared_ptr<Ship::Window> window = context ? context->GetWindow() : nullptr;

    if (window != nullptr) {
        if (active) {
            if (window->IsMouseCaptured()) {
                window->SetMouseCapture(false);
            }
        } else if (sWasActive && window->IsFullscreen()) {
            std::shared_ptr<Ship::Gui> gui = window->GetGui();
            const bool menuVisible = (gui != nullptr) && gui->GetMenuOrMenubarVisible();

            window->SetMouseCapture(!(menuVisible || window->ShouldForceCursorVisibility()));
        }
    }
    sWasActive = active;
}

void RenderToScreen() {
    if ((sContext == nullptr) || !sActive || !sDocumentShown) {
        return;
    }
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    ImGuiIO& io = ImGui::GetIO();

    if ((drawList == nullptr) || (io.Fonts == nullptr)) {
        return;
    }
    sRenderInterface.SetDrawContext(drawList, io.Fonts->TexID, ImGui::GetFontTexUvWhitePixel());
    sContext->Update();
    sContext->Render();
    sRenderInterface.SetDrawContext(nullptr, 0, ImVec2(0.0f, 0.0f));
}

void GameDraw(float imageX, float imageY, float imageW, float imageH) {
    if ((sContext == nullptr) || !sActive || !sDocumentShown) {
        return;
    }
    bool blocked = CoopUi::WindowVisible();
    if (!blocked) {
        std::shared_ptr<Ship::Context> context = Ship::Context::GetInstance();
        std::shared_ptr<Ship::Window> window = context ? context->GetWindow() : nullptr;
        std::shared_ptr<Ship::Gui> gui = window ? window->GetGui() : nullptr;
        blocked = (gui != nullptr) && gui->GetMenuOrMenubarVisible();
    }
    ImGuiContext* imgui = ImGui::GetCurrentContext();
    if ((imgui != nullptr) &&
        (((imgui->HoveredWindow != nullptr) && (imgui->HoveredWindow != ImGui::GetCurrentWindow())) ||
         (imgui->OpenPopupStack.Size > 0))) {
        blocked = true;
    }
    float lobbyX = 0.0f;
    float lobbyY = 0.0f;
    if ((imageW > 0.0f) && (imageH > 0.0f) && !blocked) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        lobbyX = (mouse.x - imageX) * ((float) kLobbyWidth / imageW);
        lobbyY = (mouse.y - imageY) * ((float) kLobbyHeight / imageH);
    }
    const bool inside = !blocked && (imageW > 0.0f) && (imageH > 0.0f) && (lobbyX >= 0.0f) &&
                        (lobbyX < (float) kLobbyWidth) && (lobbyY >= 0.0f) &&
                        (lobbyY < (float) kLobbyHeight);
    if (inside) {
        CoopLobbyRml_MouseMove((int32_t) lobbyX, (int32_t) lobbyY, true);
        CoopLobbyRml_MouseButton(ImGui::IsMouseDown(ImGuiMouseButton_Left));
    } else {
        CoopLobbyRml_MouseMove(0, 0, false);
    }
    sRenderInterface.SetImage(imageX, imageY, imageW, imageH);
    CoopLobbyRml_Render();
    sRenderInterface.SetImage(0.0f, 0.0f, 0.0f, 0.0f);
}
#endif

} // namespace

extern "C" {

void CoopLobbyRml_Setup(void) {
    if (sContext != nullptr) {
        return;
    }
    SetRenderInterface(&sRenderInterface);
    SetFontEngineInterface(&sFontEngine);
    if (!Rml::Initialise()) {
        return;
    }
    sRmlInitialised = true;
    sContext = Rml::CreateContext("coop-lobby", Vector2i(kLobbyWidth, kLobbyHeight));
    if (sContext == nullptr) {
        Rml::Shutdown();
        sRmlInitialised = false;
        return;
    }
    sDocument = sContext->LoadDocumentFromMemory(kLobbyRml, "coop_lobby.rml");
    if ((sDocument == nullptr) || !CacheElements()) {
        sContext->UnloadAllDocuments();
        Rml::RemoveContext("coop-lobby");
        sContext = nullptr;
        sDocument = nullptr;
        Rml::Shutdown();
        sRmlInitialised = false;
        return;
    }
    sDocument->Hide();
    sDocumentShown = false;
    sContext->Update();
#ifndef COOP_LOBBY_RML_HEADLESS
    Ship::SetGuiPostGameDrawCallback(GameDraw);
#endif
}

void CoopLobbyRml_Shutdown(void) {
#ifndef COOP_LOBBY_RML_HEADLESS
    Ship::SetGuiPostGameDrawCallback(nullptr);
    UpdateLobbyMouseCapture(false);
#endif
    if (sContext != nullptr) {
        sContext->UnloadAllDocuments();
        Rml::RemoveContext("coop-lobby");
        sContext = nullptr;
        sDocument = nullptr;
    }
    if (sRmlInitialised) {
        Rml::Shutdown();
        sRmlInitialised = false;
    }
    sActive = false;
    sDocumentShown = false;
    sMouseIn = false;
    sMouseDown = false;
    sContentEl = nullptr;
    sModelRowMarkup.clear();
    sModelRowLabel[0] = '\0';
    sModelRowModel = -1;
    sShipRowMarkup.clear();
    sShipRowLabel[0] = '\0';
    sShipRowScheme = -1;
    sShipRowAccent = -1;
    sTitleEl = nullptr;
    sStatusEl = nullptr;
    sPlayersEl = nullptr;
    sHintEl = nullptr;
    sMessageEl = nullptr;
    sVersionEl = nullptr;
    sUpdateEl = nullptr;
    sControlsEl = nullptr;
    sRulesEl = nullptr;
    sRowsEl = nullptr;
    sLogEl = nullptr;
    sChatEl = nullptr;
    sCountdownEl = nullptr;
    sCountdownTop = -1;
    for (int32_t i = 0; i < COOP_SESSION_PLAYERS; i++) {
        sPlayerEls[i] = nullptr;
        sSwatchEls[i] = nullptr;
        sPlayerTextEls[i] = nullptr;
        sPicEls[i] = nullptr;
        sPicShown[i] = false;
        sPicSig[i] = 0;
        sPicMarkup[i].clear();
    }
    for (int32_t i = 0; i < COOP_LOBBY_ROWS; i++) {
        sRowEls[i] = nullptr;
    }
    for (int32_t i = 0; i < kStarCount; i++) {
        sStarEls[i] = nullptr;
    }
}

void CoopLobbyRml_SetAction(CoopLobbyRmlAction action) {
    sAction = action;
}

void CoopLobbyRml_Update(const CoopLobbyView* view) {
    const bool active = (view != nullptr) && view->active;

    if (sContext == nullptr) {
        sActive = active;
        return;
    }
    sActive = active;
#ifndef COOP_LOBBY_RML_HEADLESS
    UpdateLobbyMouseCapture(active);
#endif
    if (!active) {
        if (sDocumentShown && (sDocument != nullptr)) {
            sDocument->Hide();
            sDocumentShown = false;
            sContext->Update();
        }
        ReleaseRmlMouse();
        return;
    }
    if (sDocument != nullptr) {
        if (!sDocumentShown) {
            sDocument->Show(ModalFlag::None, FocusFlag::None);
            sDocumentShown = true;
        }
        SyncView(view);
        sContext->Update();
    }
}

void CoopLobbyRml_MouseMove(int32_t x, int32_t y, bool inside) {
    if ((sContext == nullptr) || !sActive) {
        return;
    }
    if (!inside) {
        ReleaseRmlMouse();
        return;
    }
    if ((x < 0) || (x >= kLobbyWidth) || (y < 0) || (y >= kLobbyHeight)) {
        CoopLobbyRml_MouseMove(x, y, false);
        return;
    }
    sContext->ProcessMouseMove((int) x, (int) y, 0);
    sMouseIn = true;
}

void CoopLobbyRml_MouseButton(bool down) {
    if ((sContext == nullptr) || !sActive) {
        return;
    }
    if (down == sMouseDown) {
        return;
    }
    sMouseDown = down;
    if (down) {
        sContext->ProcessMouseButtonDown(0, 0);
    } else {
        sContext->ProcessMouseButtonUp(0, 0);
    }
}

void CoopLobbyRml_Render(void) {
    if ((sContext == nullptr) || !sActive || !sDocumentShown) {
        return;
    }
#ifndef COOP_LOBBY_RML_HEADLESS
    RenderToScreen();
#else
    sContext->Update();
    sContext->Render();
#endif
}

} // extern "C"

#endif

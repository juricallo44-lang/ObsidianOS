// Messages - peer-to-peer chat between PocketlumeOS devices (ESP-NOW + LAN
// UDP via ChatService): online-now strip, Broadcast room, threads with unread
// counts, conversation bubbles with delivery ticks, retry, share intent.
#pragma once
#include "AppBase.h"

AppBase *createMessagesApp();

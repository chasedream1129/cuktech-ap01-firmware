#pragma once

enum class Ap01NetEvent {
    Listen, Accept, Poll, Receive, Send, CloseBusy, Close, Occupancy, Wifi,
    Socket, Configure, Bind, Cleanup, TcpListenLock, UdpListenLock
};
// Service identifiers: App=0, maintenance=1, Wi-Fi=2.
using Ap01NetEventSink = void (*)(void *,Ap01NetEvent,int);

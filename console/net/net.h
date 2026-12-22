// The network piece for a game's IOP (docs/games.md): what ps2mcp uses of a network and no
// more, in place of PS2SDK's whole stack, which most games leave no room for. One address,
// ARP answered, IPv4 without fragments, ICMP's echo answered, and one TCP connection, which
// it listens for and never makes.
//
// This is the part that knows the protocols, and nothing of the machine: it's compiled for
// the IOP (module.c) and for a PC (tests/net), where it's tried against Linux's own TCP.
// It's called from one thread at a time, takes frames as they come and the time as it
// passes, and asks for a frame's worth of memory when it has one to send.
//
// What it leaves out of TCP, which the other end makes up for: a segment that comes out of
// order isn't kept but asked for again; there's no congestion window, on a wire to the
// next machine; no options but the segment's size; and what's lost is sent again from the
// first byte not acknowledged.
#ifndef PS2MCP_NET_H
#define PS2MCP_NET_H

// clang-format off
enum {
    NET_FRAME = 1514,    // The most a frame is, without its check
    NET_RECEIVED = 4096, // Bytes come and not yet taken: the window the other end sees
    NET_TO_SEND = 4096,  // Bytes given and not yet acknowledged
};
// clang-format on

// Before anything else, once. Then who it is: the address it answers to, the hardware's
// and the network's, and the port it listens on, which may be said again when one changes.
void net_start(void);
void net_is(const unsigned char mac[6], const unsigned char address[4], unsigned short port);
// Tells the wire who has the address, as a machine does when its link comes up
void net_announce(void);
// A frame that came, from its first byte
void net_frame(const unsigned char *frame, unsigned length);
// The time now, in milliseconds from any start: what's waited for is looked at
void net_time(unsigned now);

// The connection, as what uses it sees it. One is open from when the other end's is made
// until net_hang_up, whatever became of it in between; only then is another listened for.
int net_open(void);
// Bytes that came, up to `most`: how many were taken
unsigned net_take(void *to, unsigned most);
// Nothing more will come: the other end closed or the connection was lost, and all is taken
int net_ended(void);
// The connection was lost, not closed
int net_lost(void);
// Bytes to send: how many were taken, which is fewer when there's no room yet
unsigned net_give(const void *from, unsigned size);
// Whether bytes can be given at all: not once the connection is lost or hung up
int net_takes(void);
void net_hang_up(void);

// What the machine gives it. Memory for a frame to send, NET_FRAME bytes, or 0 when there's
// none, and that frame's sending, with its length; and a word that anything above changed,
// for whoever waits on it.
unsigned char *net_frame_to_send(void);
void net_send(unsigned char *frame, unsigned length);
void net_changed(void);

#endif

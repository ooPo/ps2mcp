// The network piece's protocols (net.h says what it is and what it leaves out).
//
// Everything is read and written a byte at a time: a frame's fields aren't on the
// boundaries the IOP's processor wants for a word.

#include "net.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

// clang-format off
enum {
    ETHERNET = 14, IP = 20, TCP = 20,
    TYPE_IP = 0x0800, TYPE_ARP = 0x0806,
    ICMP = 1, PROTOCOL_TCP = 6,
    FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16,
    SEGMENT = 1460,                         // The most data in a segment on Ethernet
    FIRST_WAIT = 500, LONGEST_WAIT = 8000,  // Milliseconds before what's unacknowledged is sent again
    TRIES = 10,                             // Times it's sent again before the connection is given up
    CHALLENGE = 3000,                       // Milliseconds the other end has to show it's there, when another asks
    LINGER = 3000,                          // Milliseconds a connection hung up has to finish closing
    LISTENING = 0, ANSWERED = 1, CONNECTED = 2,
};
// clang-format on

static struct {
    u8 mac[6], address[4];
    u16 port, identification;
    u32 now;

    // The connection
    u8 state;
    u8 open, lost;  // As what uses it sees it
    u8 they_closed; // Their FIN has come
    u8 closing, fin_sent, fin_acknowledged;
    u8 their_mac[6], their_address[4];
    u16 their_port, their_segment;
    u32 first, unacknowledged, next, highest, their_window; // Sequence numbers of ours
    u32 expected;                                           // And the next of theirs
    u8 waiting, tries, repeats;
    u32 wait, wait_until, challenge_until, linger_until;

    // Bytes come and not taken, and bytes given and not acknowledged, each a ring by two counts
    u8 received[NET_RECEIVED], to_send[NET_TO_SEND];
    u32 received_in, received_out, to_send_in, to_send_out;
} net;

static u16 get16(const u8 *at) {
    return (u16)(at[0] << 8 | at[1]);
}
static u32 get32(const u8 *at) {
    return (u32)at[0] << 24 | (u32)at[1] << 16 | (u32)at[2] << 8 | at[3];
}
static void put16(u8 *at, u32 value) {
    at[0] = (u8)(value >> 8), at[1] = (u8)value;
}
static void put32(u8 *at, u32 value) {
    put16(at, value >> 16), put16(at + 2, value);
}

static void copy(u8 *to, const u8 *from, u32 size) {
    while (size--) {
        *to++ = *from++;
    }
}

static int same(const u8 *a, const u8 *b, u32 size) {
    while (size--) {
        if (*a++ != *b++) {
            return 0;
        }
    }
    return 1;
}

// The Internet's sum over some bytes, carried on from `sum`
static u32 add_up(const u8 *at, u32 size, u32 sum) {
    for (; size > 1; at += 2, size -= 2) {
        sum += get16(at);
    }
    if (size) {
        sum += (u32)at[0] << 8;
    }
    return sum;
}

static u16 fold(u32 sum) {
    while (sum >> 16) {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return (u16)~sum;
}

static u32 window(void) {
    return NET_RECEIVED - (net.received_in - net.received_out);
}

// ---------------------------------------------------------------------------------------
// Frames out.

// An Ethernet header and an IP header for `size` bytes after them, to an address
static void headers(u8 *frame, const u8 *to_mac, const u8 *to_address, u32 protocol, u32 size) {
    u8 *ip = frame + ETHERNET;
    copy(frame, to_mac, 6);
    copy(frame + 6, net.mac, 6);
    put16(frame + 12, TYPE_IP);
    ip[0] = 0x45, ip[1] = 0;
    put16(ip + 2, IP + size);
    put16(ip + 4, net.identification++);
    put16(ip + 6, 0x4000); // Not to be broken up
    ip[8] = 64, ip[9] = (u8)protocol;
    put16(ip + 10, 0);
    copy(ip + 12, net.address, 4);
    copy(ip + 16, to_address, 4);
    put16(ip + 10, fold(add_up(ip, IP, 0)));
}

// A segment: its flags, its number, and bytes of what's to send from `offset` past the
// first unacknowledged. With SYN it says the most a segment may carry. Returns whether
// there was a frame to send it in.
static int segment_to(const u8 *to_mac, const u8 *to_address, u32 to_port, u32 flags, u32 number, u32 acknowledges,
                      u32 offset, u32 size) {
    u8 *frame = net_frame_to_send();
    if (!frame) {
        return 0;
    }
    const u32 header = flags & SYN ? TCP + 4 : TCP;
    u8 *tcp = frame + ETHERNET + IP;
    headers(frame, to_mac, to_address, PROTOCOL_TCP, header + size);
    put16(tcp, net.port);
    put16(tcp + 2, to_port);
    put32(tcp + 4, number);
    put32(tcp + 8, acknowledges);
    tcp[12] = (u8)(header / 4 << 4), tcp[13] = (u8)flags;
    put16(tcp + 14, flags & RST ? 0 : window());
    put16(tcp + 16, 0);
    put16(tcp + 18, 0);
    if (flags & SYN) {
        tcp[20] = 2, tcp[21] = 4;
        put16(tcp + 22, SEGMENT);
    }
    for (u32 i = 0; i < size; ++i) {
        tcp[header + i] = net.to_send[(net.to_send_out + offset + i) % NET_TO_SEND];
    }
    u32 sum = add_up(frame + ETHERNET + 12, 8, PROTOCOL_TCP + header + size);
    put16(tcp + 16, fold(add_up(tcp, header + size, sum)));
    net_send(frame, ETHERNET + IP + header + size);
    return 1;
}

static int segment(u32 flags, u32 number, u32 offset, u32 size) {
    return segment_to(net.their_mac, net.their_address, net.their_port, flags, number, net.expected, offset, size);
}

static void acknowledge(void) {
    segment(ACK, net.next, 0, 0);
}

// Sends what there's room at the other end for. `probe` lets one byte go to a window
// that's shut, to learn when it opens.
static void push(int probe) {
    for (;;) {
        const u32 flying = net.next - net.unacknowledged, given = net.to_send_in - net.to_send_out;
        if (flying < given) {
            const u32 room = net.their_window ? net.their_window : (u32)(probe && flying == 0);
            if (flying >= room) {
                break;
            }
            u32 size = given - flying;
            size = size < net.their_segment ? size : net.their_segment;
            size = size < room - flying ? size : room - flying;
            if (!segment(flying + size == given ? ACK | PSH : ACK, net.next, flying, size)) {
                break;
            }
            net.next += size;
        } else if (net.closing && !net.fin_sent) {
            if (!segment(FIN | ACK, net.next, 0, 0)) {
                break;
            }
            ++net.next;
            net.fin_sent = 1;
        } else {
            break;
        }
    }
    if ((int)(net.next - net.highest) > 0) {
        net.highest = net.next;
    }
    const int owed = net.to_send_in != net.to_send_out || (net.closing && !net.fin_acknowledged);
    if (owed && !net.waiting) {
        net.waiting = 1;
        net.wait_until = net.now + net.wait;
    } else if (!owed) {
        net.waiting = 0;
    }
}

// The connection is over, as far as the wire goes: the next is listened for once what
// uses this one has hung up
static void forget(int lost) {
    net.state = LISTENING;
    net.lost |= (u8)lost;
    net.waiting = 0;
    net.challenge_until = net.linger_until = 0;
    net_changed();
}

static void reset_them(void) {
    segment(RST | ACK, net.next, 0, 0);
}

// ---------------------------------------------------------------------------------------
// Frames in.

static void arp(const u8 *frame, u32 length) {
    const u8 *in = frame + ETHERNET;
    // A request, for an IPv4 address on Ethernet, and the address is ours
    if (length < ETHERNET + 28 || get16(in) != 1 || get16(in + 2) != TYPE_IP || in[4] != 6 || in[5] != 4 ||
        get16(in + 6) != 1 || !same(in + 24, net.address, 4)) {
        return;
    }
    u8 *out = net_frame_to_send();
    if (!out) {
        return;
    }
    copy(out, in + 8, 6);
    copy(out + 6, net.mac, 6);
    put16(out + 12, TYPE_ARP);
    copy(out + ETHERNET, in, 6);
    put16(out + ETHERNET + 6, 2);
    copy(out + ETHERNET + 8, net.mac, 6);
    copy(out + ETHERNET + 14, net.address, 4);
    copy(out + ETHERNET + 18, in + 8, 10);
    net_send(out, ETHERNET + 28);
}

void net_announce(void) {
    u8 *out = net_frame_to_send();
    if (!out) {
        return;
    }
    for (int i = 0; i < 6; ++i) {
        out[i] = 0xFF;
        out[ETHERNET + 18 + i] = 0;
    }
    copy(out + 6, net.mac, 6);
    put16(out + 12, TYPE_ARP);
    put16(out + ETHERNET, 1);
    put16(out + ETHERNET + 2, TYPE_IP);
    out[ETHERNET + 4] = 6, out[ETHERNET + 5] = 4;
    put16(out + ETHERNET + 6, 1);
    copy(out + ETHERNET + 8, net.mac, 6);
    copy(out + ETHERNET + 14, net.address, 4);
    copy(out + ETHERNET + 24, net.address, 4);
    net_send(out, ETHERNET + 28);
}

static void echo(const u8 *frame, const u8 *ip, const u8 *in, u32 size) {
    if (size < 8 || in[0] != 8 || fold(add_up(in, size, 0)) != 0) {
        return;
    }
    u8 *out = net_frame_to_send();
    if (!out) {
        return;
    }
    headers(out, frame + 6, ip + 12, ICMP, size);
    u8 *icmp = out + ETHERNET + IP;
    copy(icmp, in, size);
    icmp[0] = 0;
    put16(icmp + 2, 0);
    put16(icmp + 2, fold(add_up(icmp, size, 0)));
    net_send(out, ETHERNET + IP + size);
}

// A segment that belongs to no connection is answered with a reset, as TCP has it
static void refuse(const u8 *frame, const u8 *ip, const u8 *in, u32 flags, u32 data) {
    if (flags & RST) {
        return;
    }
    if (flags & ACK) {
        segment_to(frame + 6, ip + 12, get16(in), RST, get32(in + 8), 0, 0, 0);
    } else {
        segment_to(frame + 6, ip + 12, get16(in), RST | ACK, 0,
                   get32(in + 4) + data + (flags & SYN ? 1 : 0) + (flags & FIN ? 1 : 0), 0, 0);
    }
}

static void tcp(const u8 *frame, const u8 *ip, const u8 *in, u32 size) {
    if (size < TCP || fold(add_up(in, size, add_up(ip + 12, 8, PROTOCOL_TCP + size))) != 0) {
        return;
    }
    const u32 header = (u32)(in[12] >> 4) * 4, flags = in[13], number = get32(in + 4), acknowledged = get32(in + 8);
    if (header < TCP || header > size || get16(in + 2) != net.port) {
        return;
    }
    const u8 *bytes = in + header;
    u32 data = size - header;
    const int theirs = net.state != LISTENING && same(ip + 12, net.their_address, 4) && get16(in) == net.their_port;

    if (!theirs) {
        if (net.state == LISTENING && !net.open && (flags & (SYN | ACK | RST | FIN)) == SYN) {
            // A connection asked for, and none there: it's answered
            copy(net.their_mac, frame + 6, 6);
            copy(net.their_address, ip + 12, 4);
            net.their_port = get16(in);
            net.their_segment = 536;
            for (u32 at = TCP; at + 1 < header && in[at] != 0;) {
                if (in[at] == 1) {
                    ++at;
                    continue;
                }
                if (in[at] == 2 && in[at + 1] == 4 && at + 4 <= header) {
                    net.their_segment = get16(in + at + 2);
                }
                if (in[at + 1] < 2) {
                    break;
                }
                at += in[at + 1];
            }
            net.their_segment = net.their_segment < SEGMENT ? net.their_segment : SEGMENT;
            net.their_segment = net.their_segment ? net.their_segment : 1;
            net.first = net.first * 1103515245 + 12345 + net.now + number;
            net.unacknowledged = net.first;
            net.next = net.highest = net.first + 1;
            net.expected = number + 1;
            net.their_window = get16(in + 14);
            net.they_closed = net.closing = net.fin_sent = net.fin_acknowledged = net.lost = 0;
            net.received_in = net.received_out = net.to_send_in = net.to_send_out = 0;
            net.tries = net.repeats = 0;
            net.wait = FIRST_WAIT;
            net.state = ANSWERED;
            segment(SYN | ACK, net.first, 0, 0);
            net.waiting = 1;
            net.wait_until = net.now + net.wait;
            return;
        }
        refuse(frame, ip, in, flags, data);
        // One there already, and another asks: the one there may have gone without a word,
        // so it's asked to show itself, and given up if it doesn't
        if (net.state == CONNECTED && flags & SYN && !net.challenge_until) {
            segment(ACK, net.next - 1, 0, 0);
            net.challenge_until = net.now + CHALLENGE ? net.now + CHALLENGE : 1;
        }
        return;
    }

    if (flags & RST) {
        if (number == net.expected || net.state == ANSWERED) {
            forget(1);
        }
        return;
    }
    if (flags & SYN) {
        if (net.state == ANSWERED && number + 1 == net.expected) {
            segment(SYN | ACK, net.first, 0, 0); // Ours was lost: again
        } else {
            acknowledge();
        }
        return;
    }
    if (!(flags & ACK)) {
        return;
    }
    // It's there: what's sent again from here on isn't counted against it. A window it
    // keeps shut is asked after for as long as it answers.
    net.challenge_until = 0;
    net.tries = 0;
    if (net.state == ANSWERED) {
        if (acknowledged != net.first + 1) {
            refuse(frame, ip, in, flags, data);
            return;
        }
        net.state = CONNECTED;
        net.unacknowledged = net.first + 1;
        net.open = 1;
        net.waiting = 0;
        net_changed();
    }

    // What of ours it acknowledges
    const u32 newly = acknowledged - net.unacknowledged;
    if (newly != 0 && newly <= net.highest - net.unacknowledged) {
        const u32 given = net.to_send_in - net.to_send_out;
        net.to_send_out += newly < given ? newly : given;
        if (newly > given && net.fin_sent) {
            net.fin_acknowledged = 1;
        }
        net.unacknowledged = acknowledged;
        if ((int)(net.next - acknowledged) < 0) {
            net.next = acknowledged;
        }
        net.repeats = 0;
        net.wait = FIRST_WAIT;
        net.waiting = 0;
        net.their_window = get16(in + 14);
        net_changed();
    } else if (newly == 0) {
        net.their_window = get16(in + 14);
        // The same acknowledgement three times over, with nothing else: a segment was lost
        if (data == 0 && !(flags & FIN) && net.next != net.unacknowledged && ++net.repeats == 3) {
            net.next = net.unacknowledged;
            net.fin_sent = net.fin_acknowledged;
        }
    }

    // What of theirs it brings: only what comes next is taken
    if (data || flags & FIN) {
        u32 behind = net.expected - number;
        if (behind <= data && (int)behind >= 0) {
            bytes += behind, data -= behind;
            const u32 room = window(), taken = data < room ? data : room;
            for (u32 i = 0; i < taken; ++i) {
                net.received[(net.received_in + i) % NET_RECEIVED] = bytes[i];
            }
            net.received_in += taken;
            net.expected += taken;
            if (flags & FIN && taken == data && !net.they_closed) {
                ++net.expected;
                net.they_closed = 1;
            }
            if (taken || net.they_closed) {
                net_changed();
            }
        }
        acknowledge();
    }

    push(0);
    if (net.fin_acknowledged && net.they_closed) {
        forget(0);
    }
}

void net_frame(const unsigned char *frame, unsigned length) {
    if (length < ETHERNET + IP) {
        return;
    }
    const u32 type = get16(frame + 12);
    if (type == TYPE_ARP) {
        arp(frame, length);
        return;
    }
    const u8 *ip = frame + ETHERNET;
    const u32 header = (u32)(ip[0] & 15) * 4, total = get16(ip + 2);
    // IPv4, whole, to us, and all of it there
    if (type != TYPE_IP || ip[0] >> 4 != 4 || header < IP || total < header || total > length - ETHERNET ||
        get16(ip + 6) & 0x3FFF || !same(ip + 16, net.address, 4) || fold(add_up(ip, header, 0)) != 0) {
        return;
    }
    if (ip[9] == ICMP) {
        echo(frame, ip, ip + header, total - header);
    } else if (ip[9] == PROTOCOL_TCP) {
        tcp(frame, ip, ip + header, total - header);
    }
}

void net_time(unsigned now) {
    net.now = now;
    if (net.state != LISTENING && net.waiting && (int)(now - net.wait_until) >= 0) {
        if (++net.tries > TRIES) {
            reset_them();
            forget(1);
            return;
        }
        net.wait = net.wait * 2 < LONGEST_WAIT ? net.wait * 2 : LONGEST_WAIT;
        net.wait_until = now + net.wait;
        if (net.state == ANSWERED) {
            segment(SYN | ACK, net.first, 0, 0);
        } else {
            // Again, from the first byte not acknowledged
            net.next = net.unacknowledged;
            net.fin_sent = net.fin_acknowledged;
            push(1);
        }
    }
    if (net.state == CONNECTED && net.challenge_until && (int)(now - net.challenge_until) >= 0) {
        reset_them();
        forget(1);
    }
    if (net.state != LISTENING && net.linger_until && (int)(now - net.linger_until) >= 0) {
        reset_them();
        forget(0);
    }
}

// ---------------------------------------------------------------------------------------
// The connection, for what uses it.

void net_start(void) {
    for (u32 i = 0; i < sizeof net; ++i) {
        ((u8 *)&net)[i] = 0;
    }
}

void net_is(const unsigned char mac[6], const unsigned char address[4], unsigned short port) {
    copy(net.mac, mac, 6);
    copy(net.address, address, 4);
    net.port = port;
    net.first += get32(mac + 2);
}

int net_takes(void) {
    return net.state == CONNECTED && net.open && !net.closing;
}

int net_open(void) {
    return net.open;
}
int net_lost(void) {
    return net.lost;
}
int net_ended(void) {
    return net.open && net.received_in == net.received_out && (net.they_closed || net.state != CONNECTED);
}

unsigned net_take(void *to, unsigned most) {
    const u32 before = window(), there = net.received_in - net.received_out, taken = most < there ? most : there;
    for (u32 i = 0; i < taken; ++i) {
        ((u8 *)to)[i] = net.received[(net.received_out + i) % NET_RECEIVED];
    }
    net.received_out += taken;
    // The other end is told when a window too small for a segment has become room for one
    if (net.state == CONNECTED && before < SEGMENT && window() >= SEGMENT) {
        acknowledge();
    }
    return taken;
}

unsigned net_give(const void *from, unsigned size) {
    if (!net_takes()) {
        return 0;
    }
    const u32 room = NET_TO_SEND - (net.to_send_in - net.to_send_out), taken = size < room ? size : room;
    for (u32 i = 0; i < taken; ++i) {
        net.to_send[(net.to_send_in + i) % NET_TO_SEND] = ((const u8 *)from)[i];
    }
    net.to_send_in += taken;
    push(0);
    return taken;
}

void net_hang_up(void) {
    if (!net.open) {
        return;
    }
    net.open = 0;
    net.received_in = net.received_out = 0;
    if (net.state == CONNECTED) {
        net.closing = 1;
        net.linger_until = net.now + LINGER ? net.now + LINGER : 1;
        push(0);
        if (net.fin_acknowledged && net.they_closed) {
            forget(0);
        }
    } else if (net.state == ANSWERED) {
        forget(0);
    }
}

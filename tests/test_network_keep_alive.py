"""Compile the production keep-alive block with real loopback UDP sockets."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "android/host/network.c"

HARNESS = r'''
#include <arpa/inet.h>
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#define NET_SOCKETS 8
static struct { int used, type, fd; } sockets[NET_SOCKETS];
__ALIVE_DECL__
static pthread_mutex_t net_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t fake_ns = 1000000000ULL;
static uint64_t void_monotonic_ns(void) { return fake_ns; }
static int is_broadcast(uint32_t address) { return address == htonl(INADDR_BROADCAST); }
static int ut3_beacon(const uint8_t *data, ssize_t size, char kind)
{ return size >= 1 && data[0] == (uint8_t)kind; }
static void void_log(const char *format, ...) { (void)format; }
__PRODUCTION_BLOCK__

static int receiver, receiver_b, sender;
static struct sockaddr_in peer_a, peer_b;
static void init_sockets(void)
{
    receiver = socket(AF_INET, SOCK_DGRAM, 0); sender = socket(AF_INET, SOCK_DGRAM, 0);
    assert(receiver >= 0 && sender >= 0);
    memset(&peer_a, 0, sizeof peer_a); peer_a.sin_family = AF_INET;
    peer_a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(bind(receiver, (struct sockaddr *)&peer_a, sizeof peer_a) == 0);
    socklen_t n = sizeof peer_a;
    assert(getsockname(receiver, (struct sockaddr *)&peer_a, &n) == 0);
    receiver_b = socket(AF_INET, SOCK_DGRAM, 0); assert(receiver_b >= 0);
    memset(&peer_b, 0, sizeof peer_b); peer_b.sin_family = AF_INET;
    peer_b.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(bind(receiver_b, (struct sockaddr *)&peer_b, sizeof peer_b) == 0);
    n = sizeof peer_b; assert(getsockname(receiver_b, (struct sockaddr *)&peer_b, &n) == 0);
    sockets[0].used = 1; sockets[0].type = 2; sockets[0].fd = sender;
}
static void drain(void)
{
    struct timeval tv = {0, 0};
    setsockopt(receiver, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    uint8_t data[1600];
    while (recv(receiver, data, sizeof data, MSG_DONTWAIT) >= 0) {}
    while (recv(receiver_b, data, sizeof data, MSG_DONTWAIT) >= 0) {}
}
static int receive_one(const void *expected, size_t size, const struct sockaddr_in *to)
{
    uint8_t data[1600]; struct sockaddr_in from; socklen_t n = sizeof from;
    int target = to->sin_port == peer_b.sin_port ? receiver_b : receiver;
    ssize_t got = recvfrom(target, data, sizeof data, MSG_DONTWAIT, (struct sockaddr *)&from, &n);
    if (got < 0) return 0;
    assert((size_t)got == size && !memcmp(data, expected, size));
    assert(from.sin_family == AF_INET && from.sin_addr.s_addr == htonl(INADDR_LOOPBACK));
    return 1;
}
static void tick(uint64_t ms)
{ fake_ns += ms * 1000000ULL; void_network_keep_alive(); }
static void reset(void)
{
    memset(alive, 0, sizeof alive); drain();
    sockets[0].used = 1; sockets[0].type = 2; sockets[0].fd = sender;
}
static void qualify(const struct sockaddr_in *peer, const char *payload)
{
    for (int i = 0; i < 8; ++i) alive_sent(0, peer, payload, 5);
    for (int i = 0; i < 8; ++i) alive_heard(0, peer);
}
static void test_thresholds(void)
{
    const char payload[] = "hello";
    reset(); alive_sent(0, &peer_a, payload, 5);
    for (int i = 0; i < 8; ++i) alive_heard(0, &peer_a);
    tick(5000); assert(!receive_one(payload, 5, &peer_a));
    reset(); for (int i = 0; i < 8; ++i) alive_sent(0, &peer_a, payload, 5);
    alive_heard(0, &peer_a);
    tick(5000); assert(!receive_one(payload, 5, &peer_a));
    alive_heard(0, &peer_a);   /* the short handshake of a map that is already there */
    tick(5000); assert(receive_one(payload, 5, &peer_a));
}
static void test_repeat_cadence(void)
{
    const char payload[] = "last!"; reset(); qualify(&peer_a, payload);
    tick(4000); assert(receive_one(payload, 5, &peer_a));
    tick(3999); assert(!receive_one(payload, 5, &peer_a));
    tick(500); assert(receive_one(payload, 5, &peer_a));
    int count = 2;
    for (int i = 0; i < 915; ++i) {
        tick(100);
        while (receive_one(payload, 5, &peer_a)) ++count;
    }
    assert(count >= 24 && count <= 25);
}
static void test_old_and_excluded(void)
{
    const char payload[] = "hello";
    reset(); qualify(&peer_a, payload); tick(60001);
    assert(!receive_one(payload, 5, &peer_a));

    reset(); alive_sent(0, &peer_a, payload, 0); assert(!alive[0].sent);
    uint8_t large[1401] = {0}; alive_sent(0, &peer_a, large, sizeof large); assert(!alive[0].sent);
    struct sockaddr_in broadcast = peer_a; broadcast.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    alive_sent(0, &broadcast, payload, 5); assert(!alive[0].sent);
    const uint8_t query[] = {'Q'}; alive_sent(0, &peer_a, query, sizeof query); assert(!alive[0].sent);
    const uint8_t answer[] = {'R'}; alive_sent(0, &peer_a, answer, sizeof answer); assert(!alive[0].sent);
    const uint8_t gamespy[] = {0xFE, 0xFD, 9, 1, 2, 3, 4}; alive_sent(0, &peer_a, gamespy, sizeof gamespy); assert(!alive[0].sent);
    const uint8_t nat[] = {0xFD, 0xFC, 0x1E, 0x66, 0x6A, 0xB2, 3, 0}; alive_sent(0, &peer_a, nat, sizeof nat); assert(!alive[0].sent);
}
static void test_peer_reset_and_heard(void)
{
    const char payload[] = "hello"; reset(); qualify(&peer_a, payload);
    alive_sent(0, &peer_b, payload, 5);
    assert(alive[0].sent == 1 && alive[0].heard == 0);
    alive_heard(0, &peer_a); assert(alive[0].heard == 0);
    for (int i = 0; i < 7; ++i) alive_sent(0, &peer_b, payload, 5);
    for (int i = 0; i < 8; ++i) alive_heard(0, &peer_b);
    assert(alive[0].heard == 8);
    tick(5000); assert(receive_one(payload, 5, &peer_b));
}
static void test_slot_type(void)
{
    const char payload[] = "hello"; reset(); qualify(&peer_a, payload);
    sockets[0].used = 0; tick(5000); assert(!receive_one(payload, 5, &peer_a));
    sockets[0].used = 1; sockets[0].type = 1; tick(5000); assert(!receive_one(payload, 5, &peer_a));
}
int main(void)
{
    init_sockets();
    test_thresholds(); test_repeat_cadence(); test_old_and_excluded();
    test_peer_reset_and_heard(); test_slot_type();
    close(sender); close(receiver); close(receiver_b);
    puts("PASS keep-alive thresholds, peer, exclusions, age, slot type, and 4 s cadence");
    return 0;
}
'''


class NetworkKeepAliveTest(unittest.TestCase):
    def test_production_keep_alive(self):
        source = SOURCE.read_text(encoding="utf-8")
        start = source.index("/* A client that loads a map for minutes")
        end = source.index("static uint32_t do_send(", start)
        block = source[start:end]
        alive_line = next(line for line in source.splitlines() if line.startswith("static struct { struct sockaddr_in to;"))
        harness = HARNESS.replace("__ALIVE_DECL__", alive_line).replace("__PRODUCTION_BLOCK__", block)
        with tempfile.TemporaryDirectory(prefix="ut3-network-alive-", dir=ROOT) as directory:
            c_file = Path(directory) / "keep_alive.c"
            binary = Path(directory) / "keep_alive"
            c_file.write_text(harness, encoding="utf-8")
            if os.name == "nt":
                def wsl_path(path):
                    drive, tail = os.path.splitdrive(str(path))
                    return "/mnt/" + drive[0].lower() + tail.replace("\\", "/")
                command = "cc -std=gnu11 -O2 -pthread " + shlex.quote(wsl_path(c_file)) + " -o " + shlex.quote(wsl_path(binary)) + " && " + shlex.quote(wsl_path(binary))
                result = subprocess.run(["wsl", "bash", "-lc", command], capture_output=True, text=True, timeout=120)
            else:
                subprocess.run(["cc", "-std=gnu11", "-O2", "-pthread", str(c_file), "-o", str(binary)], check=True, timeout=60)
                result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout.strip())


if __name__ == "__main__":
    unittest.main()

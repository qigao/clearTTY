#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

static int transfer(int fd, uint8_t *bytes, size_t length, int output) {
    size_t used = 0u;
    while (used < length) {
        ssize_t n = output ? write(fd, bytes + used, length - used) :
                             read(fd, bytes + used, length - used);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return 0;
        used += (size_t)n;
    }
    return 1;
}

static void resize_signal(int signal_number) { (void)signal_number; }

int main(int argc, char **argv) {
    if (argc != 3 || !isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO) ||
        !isatty(STDERR_FILENO) || getsid(0) != getpid() ||
        tcgetpgrp(STDIN_FILENO) != getpgrp()) return 31;
    const char *marker = getenv("CLEARTTY_PTY_MARKER");
    if (marker == NULL || strcmp(marker, "explicit environment") != 0) return 32;
    struct stat current, requested;
    if (stat(".", &current) != 0 || stat(argv[2], &requested) != 0 ||
        current.st_dev != requested.st_dev || current.st_ino != requested.st_ino) return 33;
    struct winsize size;
    if (ioctl(STDIN_FILENO, TIOCGWINSZ, &size) != 0 ||
        size.ws_col != 80u || size.ws_row != 24u) return 34;
    struct termios mode;
    if (tcgetattr(STDIN_FILENO, &mode) != 0) return 35;
    cfmakeraw(&mode);
    if (tcsetattr(STDIN_FILENO, TCSANOW, &mode) != 0) return 36;
    sigset_t signals;
    if (sigemptyset(&signals) != 0 || sigaddset(&signals, SIGWINCH) != 0 ||
        sigprocmask(SIG_BLOCK, &signals, NULL) != 0) return 37;
    /* Give SIGWINCH a non-ignored disposition while it is blocked for sigwait. */
    struct sigaction resize_action = {0};
    resize_action.sa_handler = resize_signal;
    if (sigemptyset(&resize_action.sa_mask) != 0 ||
        sigaction(SIGWINCH, &resize_action, NULL) != 0) return 37;
    uint8_t ready[] = "PTY-READY";
    if (!transfer(STDOUT_FILENO, ready, sizeof(ready) - 1u, 1)) return 38;

    if (strcmp(argv[1], "terminal") == 0) {
        uint8_t query[] = "\x1b[2J\x1b[H\x1b[38;2;10;20;30mA\x1b[0m\x1b[6n";
        uint8_t reply[6];
        if (!transfer(STDOUT_FILENO, query, sizeof(query) - 1u, 1) ||
            !transfer(STDIN_FILENO, reply, sizeof(reply), 0) ||
            memcmp(reply, "\x1b[1;2R", sizeof(reply)) != 0) return 46;
        uint8_t confirmed[] = "\x1b[2;1HREADY";
        if (!transfer(STDOUT_FILENO, confirmed, sizeof(confirmed) - 1u, 1)) return 47;
        int resized;
        if (sigwait(&signals, &resized) != 0 || resized != SIGWINCH ||
            ioctl(STDIN_FILENO, TIOCGWINSZ, &size) != 0 ||
            size.ws_col != 101u || size.ws_row != 37u) return 48;
        uint8_t input[3];
        if (!transfer(STDIN_FILENO, input, sizeof(input), 0) ||
            memcmp(input, "xyz", sizeof(input)) != 0) return 49;
        uint8_t alternate[] = "\x1b[?1049h\x1b[HALT";
        if (!transfer(STDOUT_FILENO, alternate, sizeof(alternate) - 1u, 1)) return 50;
        uint8_t finish;
        if (!transfer(STDIN_FILENO, &finish, 1u, 0) || finish != '!') return 51;
        uint8_t final[] = "\x1b[?1049l\x1b[?2026h\x1b[3;1HDONE";
        if (!transfer(STDOUT_FILENO, final, sizeof(final) - 1u, 1)) return 52;
        return 23;
    }
    if (strcmp(argv[1], "invalid-vt") == 0 ||
        strcmp(argv[1], "invalid-vt-hold") == 0) {
        uint8_t bad[] = {0xc3u, 0x28u};
        if (!transfer(STDOUT_FILENO, bad, sizeof(bad), 1)) return 53;
        if (strcmp(argv[1], "invalid-vt-hold") == 0) {
            uint8_t byte;
            return transfer(STDIN_FILENO, &byte, 1u, 0) ? 55 : 56;
        }
        return 24;
    }

    if (strcmp(argv[1], "exit-observe") == 0 || strcmp(argv[1], "eof-before-exit") == 0) {
        const int eof_first = strcmp(argv[1], "eof-before-exit") == 0;
        sigset_t release;
        if (sigemptyset(&release) != 0 || sigaddset(&release, SIGUSR1) != 0 ||
            sigprocmask(SIG_BLOCK, &release, NULL) != 0) return 74;
        char pid_text[96];
        int length = snprintf(pid_text, sizeof(pid_text), "\x1b[2;1HROOT-PID:%ld\x1b[3;1HEXIT-READY",
            (long)getpid());
        if (length <= 0 || (size_t)length >= sizeof(pid_text) ||
            !transfer(STDOUT_FILENO, (uint8_t *)pid_text, (size_t)length, 1)) return 75;
        uint8_t input;
        if (!transfer(STDIN_FILENO, &input, 1u, 0) || input != '!') return 76;
        uint8_t final[] = "\x1b[4;1HEXIT-FINAL";
        if (!transfer(STDOUT_FILENO, final, sizeof(final) - 1u, 1)) return 77;
        if (eof_first) {
            if (close(STDIN_FILENO) != 0 || close(STDOUT_FILENO) != 0 ||
                close(STDERR_FILENO) != 0) return 78;
            int received;
            if (sigwait(&release, &received) != 0 || received != SIGUSR1) return 79;
        }
        return 23;
    }

    if (strcmp(argv[1], "exit-unreaped") == 0) {
        pid_t child = getpid();
        return transfer(STDOUT_FILENO, (uint8_t *)&child, sizeof(child), 1) ? 24 : 54;
    }

    if (strcmp(argv[1], "control-resize") == 0) {
        int received;
        if (sigwait(&signals, &received) != 0 || received != SIGWINCH ||
            ioctl(STDIN_FILENO, TIOCGWINSZ, &size) != 0 ||
            size.ws_col != 101u || size.ws_row != 37u) return 59;
        uint8_t confirmed[] = "\x1b[37;1HRESIZE-OK";
        return transfer(STDOUT_FILENO, confirmed, sizeof(confirmed) - 1u, 1) ? 23 : 60;
    }

    if (strcmp(argv[1], "session-state") == 0) {
        uint8_t metadata[] = "\x1b[2J\x1b[H"
            "\x1b]2;POSIX Session\x07\x1b]7;file://localhost/session%20path\x07"
            "\x1b]9;4;1;42\x07\x1b[?2004h\x1b[?1004h"
            "\x1b]52;c;SGVsbG8=\x07\x1b]52;c;?\x07\x1b]777;notify;Denied;No notice\x07"
            "\x1b[4;1H\x1b]8;;https://example.org/osc\x07LINK\x1b]8;;\x07"
            "\x1b[5;1Hhttps://example.org/plain "
            "\x1b[1;1HSESSION-READY";
        if (!transfer(STDOUT_FILENO, metadata, sizeof(metadata) - 1u, 1)) return 66;
        uint8_t paste[15];
        if (!transfer(STDIN_FILENO, paste, sizeof(paste), 0) ||
            memcmp(paste, "\x1b[200~xyz\x1b[201~", sizeof(paste)) != 0) return 67;
        uint8_t plain[] = "\x1b[?2004l\x1b[4;1H\x1b[2K\x1b[2;1HPLAIN-READY";
        if (!transfer(STDOUT_FILENO, plain, sizeof(plain) - 1u, 1)) return 68;
        uint8_t input[3];
        if (!transfer(STDIN_FILENO, input, sizeof(input), 0) ||
            memcmp(input, "abc", sizeof(input)) != 0) return 69;
        uint8_t final[] = "\x1b[3;1HSESSION-DONE";
        return transfer(STDOUT_FILENO, final, sizeof(final) - 1u, 1) ? 23 : 70;
    }

    if (strcmp(argv[1], "clipboard") == 0) {
        uint8_t requests[] = "\x1b[2J\x1b[H\x1b[?2004h"
            "\x1b]52;c;5Lit5paH\x07\x1b]52;s;?\x07" "CLIP-READY";
        if (!transfer(STDOUT_FILENO, requests, sizeof(requests) - 1u, 1)) return 80;
        const char expected[] = "\x1b]52;s;5Lit5paH\x1b\\";
        uint8_t reply[sizeof(expected) - 1u];
        if (!transfer(STDIN_FILENO, reply, sizeof(reply), 0) ||
            memcmp(reply, expected, sizeof(reply)) != 0) return 81;
        uint8_t ready_reply[] = "\x1b[2;1HCLIP-CHECKED";
        if (!transfer(STDOUT_FILENO, ready_reply, sizeof(ready_reply) - 1u, 1)) return 82;
        uint8_t finish;
        if (!transfer(STDIN_FILENO, &finish, 1u, 0) || finish != '!') return 83;
        return 23;
    }

    if (strcmp(argv[1], "keyboard") == 0 || strcmp(argv[1], "keyboard-disabled") == 0) {
        const int enabled = strcmp(argv[1], "keyboard") == 0;
        if (!enabled) {
            uint8_t queries[] = "\x1b[?u\x1b[>3u\x1b[?u\x1b[c";
            const char expected[] = "\x1b[?1;0c";
            uint8_t replies[sizeof(expected) - 1u];
            uint8_t marker[] = "\x1b[2J\x1b[HKEY-DISABLED";
            if (!transfer(STDOUT_FILENO, queries, sizeof(queries) - 1u, 1) ||
                !transfer(STDIN_FILENO, replies, sizeof(replies), 0) ||
                memcmp(replies, expected, sizeof(replies)) != 0 ||
                !transfer(STDOUT_FILENO, marker, sizeof(marker) - 1u, 1)) return 87;
        } else {
            uint8_t queries[] = "\x1b[?u\x1b[>3u\x1b[?u\x1b[?1049h\x1b[?u\x1b[>31u\x1b[?u\x1b[?1;2004h";
            const char expected[] = "\x1b[?0u\x1b[?3u\x1b[?0u\x1b[?31u";
            uint8_t replies[sizeof(expected) - 1u];
            uint8_t ready_marker[] = "\x1b[2J\x1b[HKEY-READY";
            if (!transfer(STDOUT_FILENO, queries, sizeof(queries) - 1u, 1) ||
                !transfer(STDIN_FILENO, replies, sizeof(replies), 0) ||
                memcmp(replies, expected, sizeof(replies)) != 0 ||
                !transfer(STDOUT_FILENO, ready_marker, sizeof(ready_marker) - 1u, 1)) return 88;
            const char expected_events[] = "\x1b[97:65;2:2;65u\x1b[97:65;2:3u\x1b[0;1;20013:128512u";
            uint8_t events[sizeof(expected_events) - 1u];
            uint8_t checked[] = "\x1b[2;1HKEY-EVENTS";
            uint8_t proceed;
            if (!transfer(STDIN_FILENO, events, sizeof(events), 0) ||
                memcmp(events, expected_events, sizeof(events)) != 0 ||
                !transfer(STDOUT_FILENO, checked, sizeof(checked) - 1u, 1) ||
                !transfer(STDIN_FILENO, &proceed, 1u, 0) || proceed != 'g') return 89;
            if (ioctl(STDIN_FILENO, TIOCGWINSZ, &size) != 0 ||
                size.ws_col != 101u || size.ws_row != 37u) return 90;
            uint8_t resets[] = "\x1b[<u\x1b[?u\x1b[?1049l\x1b[?u\x1b[=4;2u\x1b[?u\x1b[!p\x1b[?u\x1b" "c\x1b[?u";
            const char expected_resets[] = "\x1b[?0u\x1b[?3u\x1b[?7u\x1b[?7u\x1b[?0u";
            uint8_t reset_replies[sizeof(expected_resets) - 1u];
            uint8_t reset_marker[] = "\x1b[2J\x1b[HKEY-RESET";
            if (!transfer(STDOUT_FILENO, resets, sizeof(resets) - 1u, 1) ||
                !transfer(STDIN_FILENO, reset_replies, sizeof(reset_replies), 0) ||
                memcmp(reset_replies, expected_resets, sizeof(reset_replies)) != 0 ||
                !transfer(STDOUT_FILENO, reset_marker, sizeof(reset_marker) - 1u, 1)) return 91;
        }
        uint8_t finish;
        return transfer(STDIN_FILENO, &finish, 1u, 0) && finish == 'z' ? 23 : 92;
    }

    if (strcmp(argv[1], "notices") == 0) {
        uint8_t first[] = "\x1b[2J\x1b[H\x1b]9;first\x07" "NOTICE-READY";
        if (!transfer(STDOUT_FILENO, first, sizeof(first) - 1u, 1)) return 84;
        uint8_t input;
        if (!transfer(STDIN_FILENO, &input, 1u, 0) || input != '!') return 85;
        uint8_t final[] =
            "\x1b]777;notify;\xe4\xb8\xad\xf0\x9f\x98\x80;second;body\x07"
            "\x1b[2;1H\x1b]133;A\x07$ \x1b]133;B\x07" "run\r\n"
            "\x1b]133;C\x07" "output\x1b]133;D;-7\x07"
            "\x1b[4;1HNOTICE-DONE";
        return transfer(STDOUT_FILENO, final, sizeof(final) - 1u, 1) ? 23 : 86;
    }

    if (strcmp(argv[1], "navigation") == 0) {
        uint8_t content[] = "\x1b[2J\x1b[H"
            "\x1b]133;A\x07$ \x1b]133;B\x07one\r\n"
            "\x1b]133;C\x07out-one\x1b]133;D;0\x07\r\n"
            "\x1b]133;A\x07$ \x1b]133;B\x07two\r\n"
            "\x1b]133;C\x07out-two\x1b]133;D;0\x07\r\n"
            "\x1b]133;A\x07$ \x1b]133;B\x07NAV-READY";
        if (!transfer(STDOUT_FILENO, content, sizeof(content) - 1u, 1)) return 71;
        uint8_t input;
        if (!transfer(STDIN_FILENO, &input, 1u, 0) || input != '!') return 72;
        uint8_t final[] = "\x1b[2;1H\x1b[2KREPLACED\x1b[6;1HNAV-DONE";
        return transfer(STDOUT_FILENO, final, sizeof(final) - 1u, 1) ? 23 : 73;
    }

    if (strcmp(argv[1], "render-source") == 0) {
        uint8_t content[] = "\x1b[2J\x1b[H\x1b[31mB\x1b[0mC"
            "\x1b]4;1;#00ff00\x07\x1b]11;#778899\x07\x1b]12;#aabbcc\x07"
            "\x1b[2;1HSCENE-READY";
        if (!transfer(STDOUT_FILENO, content, sizeof(content) - 1u, 1)) return 61;
        uint8_t input;
        if (!transfer(STDIN_FILENO, &input, 1u, 0) || input != 'h') return 62;
        uint8_t held[] = "\x1b[?2026h\x1b[3;1HHELD\x1b[6n";
        uint8_t reply[6];
        if (!transfer(STDOUT_FILENO, held, sizeof(held) - 1u, 1) ||
            !transfer(STDIN_FILENO, reply, sizeof(reply), 0) ||
            memcmp(reply, "\x1b[3;5R", sizeof(reply)) != 0) return 63;
        /* An extra native byte sequence after the reply confirms the parser
         * has admitted the hold and its content. It does not release mode2026. */
        uint8_t confirmed[] = "\x1b[0m";
        if (!transfer(STDOUT_FILENO, confirmed, sizeof(confirmed) - 1u, 1)) return 64;
        if (!transfer(STDIN_FILENO, &input, 1u, 0) || input != '!') return 65;
        return 23;
    }

    if (strcmp(argv[1], "control-input") == 0) {
        uint8_t input[3];
        if (!transfer(STDIN_FILENO, input, sizeof(input), 0) ||
            memcmp(input, "xyz", sizeof(input)) != 0) return 57;
        uint8_t confirmed[] = "\x1b[2;1HCONTROLLER-OK";
        return transfer(STDOUT_FILENO, confirmed, sizeof(confirmed) - 1u, 1) ? 23 : 58;
    }

    if (strcmp(argv[1], "hold") == 0) {
        uint8_t b;
        return transfer(STDIN_FILENO, &b, 1u, 0) ? 39 : 40;
    }
    if (strcmp(argv[1], "roundtrip") != 0) return 41;
    int received;
    if (sigwait(&signals, &received) != 0 || received != SIGWINCH ||
        ioctl(STDIN_FILENO, TIOCGWINSZ, &size) != 0 ||
        size.ws_col != 101u || size.ws_row != 37u) return 42;
    uint8_t input[8192];
    if (!transfer(STDIN_FILENO, input, sizeof(input), 0)) return 43;
    for (size_t i = 0u; i < sizeof(input); ++i)
        if (input[i] != (uint8_t)(i % 251u)) return 44;
    if (!transfer(STDOUT_FILENO, input, sizeof(input), 1)) return 45;
    return 23;
}

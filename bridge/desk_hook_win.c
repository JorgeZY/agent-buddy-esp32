// Agent Desk's Windows Claude hook. No interpreter, shell, TCP, or child
// processes. A missing bridge leaves no endpoint and is a silent success.
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0a00
#include <windows.h>
#include <bcrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_INPUT (1024u * 1024u)
#define MAX_REPLY (32u * 1024u)
#define MAC_BYTES 32
#define NONCE_BYTES 16
#define HEADER (MAC_BYTES + 1 + NONCE_BYTES + sizeof(FILETIME))

static char input[MAX_INPUT + 1];
static BYTE message[HEADER + MAX_INPUT + 1], reply[MAC_BYTES * 2 + 1 + MAX_REPLY];

// Project only the fields used by desk_hook.py, without re-encoding JSON
// values. In particular never round a number or truncate an escaped NUL in
// an approval. The bridge validates the selected JSON and all tool scopes.
typedef struct { const char *p, *end; } Span;

static const char *space(const char *p, const char *end) {
    while (p < end && (*p == ' ' || *p == '\r' || *p == '\n' || *p == '\t')) ++p;
    return p;
}

static const char *string_end(const char *p, const char *end) {
    if (p >= end || *p++ != '"') return NULL;
    while (p < end) {
        char c = *p++;
        if (c == '"') return p;
        if ((unsigned char)c < 32) return NULL;
        if (c == '\\') {
            if (p >= end) return NULL;
            ++p;
        }
    }
    return NULL;
}

static const char *value_end(const char *p, const char *end) {
    char stack[128];
    unsigned depth = 0;
    const char *start = p;
    while (p < end) {
        char c = *p;
        if (c == '"') {
            p = string_end(p, end);
            if (!p) return NULL;
            if (!depth) return p;
            continue;
        }
        if (c == '{' || c == '[') {
            if (depth == sizeof(stack)) return NULL;
            stack[depth++] = c == '{' ? '}' : ']';
        } else if (c == '}' || c == ']') {
            if (!depth) break;
            if (stack[--depth] != c) return NULL;
            if (!depth) return p + 1;
        } else if (!depth && (c == ',' || (unsigned char)c <= 32)) break;
        ++p;
    }
    return depth || start == p ? NULL : p;
}

static BOOL equal(Span s, const char *text) {
    return (size_t)(s.end - s.p) == strlen(text) && !memcmp(s.p, text, strlen(text));
}

// Iterate an object or array. A negative result rejects the entire message.
static int next_field(Span *it, Span *key, Span *value) {
    const char *p = space(it->p, it->end);
    if (p == it->end) return 0;
    if (key) {
        const char *q = string_end(p, it->end);
        if (!q || memchr(p, '\\', q - p)) return -1;
        *key = (Span){p + 1, q - 1};
        p = space(q, it->end);
        if (p == it->end || *p++ != ':') return -1;
        p = space(p, it->end);
    }
    const char *q = value_end(p, it->end);
    if (!q) return -1;
    *value = (Span){p, q};
    p = space(q, it->end);
    if (p != it->end && (*p++ != ',' || space(p, it->end) == it->end)) return -1;
    it->p = p;
    return 1;
}

static BOOL unpack(Span *span, char open, char close) {
    if (span->end - span->p < 2 || *span->p != open || span->end[-1] != close) return FALSE;
    ++span->p;
    --span->end;
    return TRUE;
}

enum Fields { EVENT = 1, CALL = 2, SAMPLE = 4, PERCENT = 8 };

// The output only removes fields and whitespace, so it fits the input bound.
static char *project(Span object, char *out, enum Fields which, int *percent) {
    static const struct { const char *name; unsigned scopes; } fields[] = {
        {"tool_name", EVENT | CALL}, {"tool_input", EVENT | CALL}, {"tool_use_id", EVENT | CALL},
        {"session_id", EVENT | SAMPLE}, {"cwd", EVENT}, {"hook_event_name", EVENT},
        {"prompt_id", EVENT}, {"notification_type", EVENT}, {"source", EVENT},
        {"agent_id", EVENT}, {"agent_type", EVENT}, {"duration_ms", EVENT}, {"tool_calls", EVENT},
        {"context_window", SAMPLE}, {"used_percentage", PERCENT}
    };
    if (!unpack(&object, '{', '}')) return NULL;
    unsigned seen = 0;
    BOOL session = FALSE;
    *out++ = '{';
    Span key, val;
    int status;
    while ((status = next_field(&object, &key, &val)) > 0) {
        size_t i = 0;
        while (i < ARRAYSIZE(fields) && !equal(key, fields[i].name)) ++i;
        if (i == ARRAYSIZE(fields) || !(fields[i].scopes & which)) continue;
        if (seen & (1u << i)) return NULL;
        if (seen) *out++ = ',';
        seen |= 1u << i;
        size_t length = key.end - key.p + 2;
        memcpy(out, key.p - 1, length);
        out += length;
        *out++ = ':';
        if (equal(key, "tool_calls") && *val.p == '[') {
            if (!unpack(&val, '[', ']')) return NULL;
            *out++ = '[';
            int n = 0;
            Span call;
            while (n < 64 && (status = next_field(&val, NULL, &call)) > 0) {
                if (n++) *out++ = ',';
                out = project(call, out, CALL, percent);
                if (!out) return NULL;
            }
            if (status < 0) return NULL;
            *out++ = ']';
        } else if (equal(key, "context_window")) {
            out = project(val, out, PERCENT, percent);
            if (!out) return NULL;
        } else {
            if (equal(key, "used_percentage")) {
                char *end;
                double number = strtod(val.p, &end);
                if (end != val.end || !(number >= 0 && number <= 100)) return NULL;
                *percent = (int)(number + .5);
            }
            if (which == SAMPLE && equal(key, "session_id"))
                session = *val.p == '"' && val.end - val.p >= 3;
            length = val.end - val.p;
            memcpy(out, val.p, length);
            out += length;
        }
    }
    if (status < 0 || (which == SAMPLE && (!session || *percent < 0))) return NULL;
    *out++ = '}';
    return out;
}

static DWORD read_payload(BOOL context, int *percent) {
    DWORD size = 0, n;
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    while (size <= MAX_INPUT) {
        if (!ReadFile(in, input + size, sizeof(input) - size, &n, NULL)) {
            if (GetLastError() != ERROR_BROKEN_PIPE) return 0;
            break;
        }
        if (!n) break;
        size += n;
    }
    if (!size || size > MAX_INPUT) return 0;
    Span object = {space(input, input + size), input + size};
    while (object.end > object.p && (unsigned char)object.end[-1] <= 32) --object.end;
    char *out = (char *)message + HEADER;
    char *end = project(object, out, context ? SAMPLE : EVENT, percent);
    return end ? (DWORD)(end - out) : 0;
}

// The bridge holds this per-user file open with delete-on-close. A crash
// removes it and the pipe. Never send a request to a different pipe owner.
typedef struct { DWORD pid; BYTE key[MAC_BYTES]; } Endpoint;

static BOOL endpoint(Endpoint *info, unsigned port) {
    static wchar_t path[32768];
    DWORD n = GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", path, ARRAYSIZE(path));
    BOOL home = !n;
    if (home) n = GetEnvironmentVariableW(L"USERPROFILE", path, ARRAYSIZE(path));
    if (!n || n > ARRAYSIZE(path) - 64) return FALSE;
    swprintf(path + n, 64, L"%ls\\.agent-desk-hook-%u.key", home ? L"\\.claude" : L"", port);
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    BY_HANDLE_FILE_INFORMATION meta;
    BOOL ok = GetFileInformationByHandle(file, &meta) &&
              !(meta.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
              !meta.nFileSizeHigh && meta.nFileSizeLow == sizeof(*info) &&
              ReadFile(file, info, sizeof(*info), &n, NULL) && n == sizeof(*info) && info->pid;
    CloseHandle(file);
    return ok;
}

static HANDLE connect_pipe(const Endpoint *info, unsigned port) {
    wchar_t path[96];
    swprintf(path, ARRAYSIZE(path), L"\\\\.\\pipe\\AgentDeskHook-v1-%u-%lu", port, info->pid);
    ULONGLONG deadline = GetTickCount64() + 150;
    for (;;) {
        HANDLE pipe = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                                  FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS, NULL);
        if (pipe != INVALID_HANDLE_VALUE) {
            ULONG pid;
            DWORD mode = PIPE_READMODE_MESSAGE;
            if (GetNamedPipeServerProcessId(pipe, &pid) && pid == info->pid &&
                SetNamedPipeHandleState(pipe, &mode, NULL, NULL)) return pipe;
            CloseHandle(pipe);
            return INVALID_HANDLE_VALUE;
        }
        // During a burst all instances can be taken before the listener has
        // posted another accept. Only a live endpoint can reach this retry.
        DWORD error = GetLastError();
        if ((error != ERROR_PIPE_BUSY && error != ERROR_FILE_NOT_FOUND) ||
            GetTickCount64() >= deadline) return INVALID_HANDLE_VALUE;
        if (!WaitNamedPipeW(path, 10)) Sleep(1);
    }
}

// Claude does not enforce timeout after launching an async hook. Bound
// each I/O ourselves, including writes to a busy or suspended bridge.
static DWORD transfer(HANDLE pipe, BOOL send, BYTE *buffer, DWORD length, DWORD timeout) {
    OVERLAPPED op = {0};
    DWORD count = 0;
    BOOL ok = send ? WriteFile(pipe, buffer, length, &count, &op)
                   : ReadFile(pipe, buffer, length, &count, &op);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(pipe, timeout) != WAIT_OBJECT_0) {
            CancelIoEx(pipe, &op);
            GetOverlappedResult(pipe, &op, &count, TRUE);
            return 0;
        }
        ok = GetOverlappedResult(pipe, &op, &count, FALSE);
    }
    return ok ? count : 0;
}

static BOOL mac(BYTE *key, BYTE *data, DWORD size, BYTE *result) {
    return BCryptHash(BCRYPT_HMAC_SHA256_ALG_HANDLE, key, MAC_BYTES, data, size, result, MAC_BYTES) == 0;
}

static BOOL matches(const BYTE *a, const BYTE *b) {
    BYTE difference = 0;
    for (int i = 0; i < MAC_BYTES; ++i) difference |= a[i] ^ b[i];
    return difference == 0;
}

static void relay(HANDLE pipe, Endpoint *info, BYTE mode, DWORD length) {
    // Frame: HMAC-SHA256 | mode | 128-bit nonce | process creation time | JSON.
    // Creation time precedes stdin parsing and scheduling delays in async hooks.
    FILETIME created, exited, kernel, user;
    BYTE *nonce = message + MAC_BYTES + 1;
    message[MAC_BYTES] = mode;
    if (BCryptGenRandom(NULL, nonce, NONCE_BYTES, BCRYPT_USE_SYSTEM_PREFERRED_RNG) ||
        !GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return;
    memcpy(nonce + NONCE_BYTES, &created, sizeof(created));
    length += HEADER;
    if (!mac(info->key, message + MAC_BYTES, length - MAC_BYTES, message) ||
        transfer(pipe, TRUE, message, length, 300) != length || mode != 'I') return;

    // Only a live bridge with an available device may start the longer wait.
    BYTE ack, digest[MAC_BYTES];
    if (transfer(pipe, FALSE, &ack, 1, 300) != 1 || ack != 'W') return;
    DWORD n = transfer(pipe, FALSE, reply, sizeof(reply), 28000);
    // The reply MAC binds the exact request (including its random nonce).
    if (n <= 2 * MAC_BYTES + 1 || reply[MAC_BYTES] != 'R' ||
        !matches(reply + MAC_BYTES + 1, message) ||
        !mac(info->key, reply + MAC_BYTES, n - MAC_BYTES, digest) || !matches(digest, reply)) return;
    DWORD written;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), reply + 2 * MAC_BYTES + 1, n - 2 * MAC_BYTES - 1, &written, NULL);
}

int main(int argc, char **argv) {
    if ((argc != 6 && argc != 7) || strcmp(argv[1], "hook") || strcmp(argv[2], "--agent") ||
        strcmp(argv[3], "claude") || strcmp(argv[4], "--port")) return 0;
    char *end;
    unsigned long port = strtoul(argv[5], &end, 10);
    if (!port || port > 65535 || *end) return 0;
    BOOL print = argc == 7 && !strcmp(argv[6], "--context");
    BYTE mode = argc == 6 ? 'S' : !strcmp(argv[6], "--interaction") ? 'I' :
                print || !strcmp(argv[6], "--context-only") ? 'C' : 0;
    if (!mode) return 0;
    Endpoint info;
    BOOL online = endpoint(&info, port);
    if (!online && !print) return 0;
    int percent = -1;
    DWORD size = read_payload(mode == 'C', &percent);
    if (!size) return 0;
    if (print) {
        printf("Context %d%%\n", percent);
        fflush(stdout);
    }
    if (!online) return 0;
    HANDLE pipe = connect_pipe(&info, port);
    if (pipe != INVALID_HANDLE_VALUE) {
        relay(pipe, &info, mode, size);
        CloseHandle(pipe);
    }
    return 0;
}

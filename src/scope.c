#include "scope.h"
#include "config.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ip_str(uint32_t ip, char *out, size_t n) {
    snprintf(out, n, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
}

/* Strict dotted quad: 4 octets, 1-3 digits, no leading zeros, <= 255. */
static int parse_ipv4(const char *s, size_t len, uint32_t *out) {
    uint32_t ip = 0;
    int octets = 0;
    size_t i = 0;
    while (octets < 4) {
        size_t start = i;
        unsigned v = 0;
        while (i < len && isdigit((unsigned char)s[i]) && i - start < 3) v = v * 10 + (unsigned)(s[i++] - '0');
        size_t nd = i - start;
        if (nd == 0 || v > 255 || (nd > 1 && s[start] == '0')) return -1;
        ip = (ip << 8) | v;
        octets++;
        if (octets < 4) { if (i >= len || s[i] != '.') return -1; i++; }
    }
    if (i != len) return -1;
    *out = ip;
    return 0;
}

static int parse_hostname(const char *s) {
    size_t len = strlen(s), lab = 0;
    int letter = 0;
    if (len == 0 || len > 253) return -1;
    for (size_t i = 0; i <= len; i++) {
        char c = s[i];
        if (c == '.' || c == 0) {
            if (lab == 0 || lab > 63) return -1;
            if (s[i - 1] == '-' || s[i - lab] == '-') return -1;
            lab = 0;
            continue;
        }
        if (!isalnum((unsigned char)c) && c != '-') return -1;
        if (isalpha((unsigned char)c)) letter = 1;
        lab++;
    }
    return letter ? 0 : -1;
}

int target_parse(const char *s, target *out) {
    memset(out, 0, sizeof *out);
    size_t len = strlen(s);
    if (len == 0 || len >= sizeof out->text) return -1;
    snprintf(out->text, sizeof out->text, "%s", s);
    const char *slash = strchr(s, '/');
    if (slash) {
        const char *p = slash + 1;
        if (!*p || strlen(p) > 2) return -1;
        for (const char *q = p; *q; q++) if (!isdigit((unsigned char)*q)) return -1;
        int prefix = atoi(p);
        if (prefix > 32 || parse_ipv4(s, (size_t)(slash - s), &out->ip)) return -1;
        out->kind = TGT_CIDR;
        out->prefix = prefix;
        return 0;
    }
    if (parse_ipv4(s, len, &out->ip) == 0) { out->kind = TGT_IP; out->prefix = 32; return 0; }
    if (parse_hostname(s) == 0) { out->kind = TGT_HOST; return 0; }
    return -1;
}

void targets_free(target_list *l) {
    free(l->items);
    l->items = NULL;
    l->n = 0;
}

int targets_load(const char *path, target_list *l) {
    memset(l, 0, sizeof *l);
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    char *text = read_file(path, NULL);
    if (!text) { snprintf(l->err, sizeof l->err, "%s: cannot read file", base); return -1; }
    int cap = 16, lineno = 0;
    l->items = malloc(sizeof *l->items * cap);
    char *save = NULL, *p = text;
    for (char *line = p; line; line = save) {
        char *nl = strchr(line, '\n');
        save = nl ? nl + 1 : NULL;
        if (nl) *nl = 0;
        lineno++;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        while (isspace((unsigned char)*line)) line++;
        size_t n = strlen(line);
        while (n && isspace((unsigned char)line[n - 1])) line[--n] = 0;
        if (!n) continue;
        target t;
        if (target_parse(line, &t)) {
            snprintf(l->err, sizeof l->err, "%s: line %d: '%.60s' is not an IP, CIDR range or hostname", base, lineno, line);
            free(text);
            return -1;
        }
        int dup = 0;
        for (int i = 0; i < l->n; i++) if (!strcmp(l->items[i].text, t.text)) dup = 1;
        if (dup) continue;
        if (l->n == cap) { cap *= 2; l->items = realloc(l->items, sizeof *l->items * cap); }
        l->items[l->n++] = t;
    }
    free(text);
    return 0;
}

int scope_current_subnet(uint32_t ip, int prefix, char *out, size_t n, char *err, size_t errlen) {
    if (ip == 0) { snprintf(err, errlen, "Not connected to a network"); return -1; }
    if (prefix < 22) {
        snprintf(err, errlen, "Subnet /%d is larger than /22. Put the range in a target list to scan it.", prefix);
        return -1;
    }
    uint32_t mask = prefix == 0 ? 0 : 0xFFFFFFFFu << (32 - prefix);
    char a[20];
    ip_str(ip & mask, a, sizeof a);
    snprintf(out, n, "%s/%d", a, prefix);
    return 0;
}

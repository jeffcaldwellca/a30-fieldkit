#ifndef FK_SCOPE_H
#define FK_SCOPE_H
#include <stddef.h>
#include <stdint.h>

typedef enum { TGT_IP, TGT_CIDR, TGT_HOST } tgt_kind;
typedef struct { tgt_kind kind; char text[256]; uint32_t ip; int prefix; } target;

/* IPv4 dotted quad, IPv4 CIDR (prefix 0-32) or hostname. Returns 0 if valid. */
int target_parse(const char *s, target *out);

typedef struct { target *items; int n; char err[200]; } target_list;
/* Loads a target file. Any bad line fails the whole file (err names file and line). */
int targets_load(const char *path, target_list *out);
void targets_free(target_list *l);

/* Network address of ip/prefix as "a.b.c.d/p"; refuses prefixes shorter than /22. */
int scope_current_subnet(uint32_t ip, int prefix, char *cidr_out, size_t n, char *err, size_t errlen);
void ip_str(uint32_t ip, char *out, size_t n);
#endif

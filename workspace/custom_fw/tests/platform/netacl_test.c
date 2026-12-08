/* Host test of netacl.c (NET_ALLOW): see run_host_tests.sh */
#include "../../src/dsomod/dsomod.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

static int fails;

static void expect(const char *list, const char *addr, int want)
{
    net_acl_t a;
    char err[96];
    net_acl_parse(list, &a, err, sizeof err);
    struct in_addr x;
    inet_aton(addr, &x);
    int got = net_acl_ok(&a, x.s_addr);
    if (got != want) { printf("FAIL: \"%s\" %s: %d, want %d\n", list, addr, got, want); fails++; }
}

static void expect_bad(const char *list, int bad, int n)
{
    net_acl_t a;
    char err[96];
    net_acl_parse(list, &a, err, sizeof err);
    if (a.bad != bad || a.n != n) { printf("FAIL: \"%s\": bad %d n %d, want %d %d (%s)\n", list, a.bad, a.n, bad, n, err); fails++; }
}

int main(void)
{
    expect("", "8.8.8.8", 1);                          /* empty: everyone */
    expect("   ", "8.8.8.8", 1);
    expect("192.168.1.0/24", "192.168.1.77", 1);
    expect("192.168.1.0/24", "192.168.2.1", 0);
    expect("192.168.1.0/24", "127.0.0.1", 1);          /* the scope itself */
    expect("192.168.1.0/24", "127.1.2.3", 1);
    expect("10.0.0.5 192.168.1.0/24", "10.0.0.5", 1);
    expect("10.0.0.5 192.168.1.0/24", "10.0.0.6", 0);
    expect("10.0.0.5,172.16.0.0/12", "172.31.255.255", 1);
    expect("10.0.0.5,172.16.0.0/12", "172.32.0.0", 0);
    expect("192.168.1.9/24", "192.168.1.200", 1);      /* host bits are dropped */
    expect("0.0.0.0/0", "1.2.3.4", 1);
    expect("10.0.0.1/32", "10.0.0.1", 1);
    expect("10.0.0.1/32", "10.0.0.2", 0);
    expect("bogus", "10.0.0.2", 0);                    /* nothing valid: only the scope */
    expect("bogus", "127.0.0.1", 1);
    expect("10.0.0.1 bogus", "10.0.0.1", 1);           /* a bad entry is skipped */
    expect_bad("10.0.0.1 256.1.1.1 1.2.3 1.2.3.4/33 1.2.3.4/ 01234.1.1.1 1.2.3.4.5 a.b.c.d", 7, 1);
    expect_bad("1.2.3.4/8 5.6.7.8\t9.9.9.9;8.8.8.8", 0, 4);
    char big[1024] = "";
    for (int i = 0; i < 40; i++) { char e[20]; snprintf(e, sizeof e, "10.0.0.%d ", i); strcat(big, e); }
    expect_bad(big, 1, NET_ACL_MAX);
    if (!fails) puts("netacl: all passed");
    return fails != 0;
}

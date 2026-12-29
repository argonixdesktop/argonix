// The account requests Settings makes, against AccountsService and polkit. The password dialog comes up three times: the
// first is answered right, the one after the lock is cancelled, the third is answered right.
#include "pdaccounts_client.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static char why[512];
static void expect(const char *what, int got, int want, const char *text)
{
	int ok = (got == 0) == (want == 0) && (!text || strstr(why, text));
	printf("%s: %s%s%s\n", ok ? "PASS" : "FAIL", what, got ? ": " : "", got ? why : "");
	fflush(stdout);
}
#define CALL(...) ({ why[0] = 0; const char *kv[] = { __VA_ARGS__ }; pdac_item it[8]; int n = 0; \
	for (unsigned i = 0; i + 1 < sizeof(kv) / sizeof(*kv); i += 2) it[n++] = (pdac_item){ kv[i], kv[i + 1], 0 }; pdac_call(it, n, why, sizeof(why)); })
static void show(void)
{
	pdac_item ask[] = { { "op", "list", 0 } };
	pdac_message m;
	if (pdac_request(ask, 1, &m) != 0) return;
	for (int i = 1; i < m.count; i++) {
		for (char *c = m.values[i]; *c; c++) if (*c == PDAC_FIELD_SEP) *c = '|';
		printf("  %s\n", m.values[i]);
	}
	pdac_free(&m);
	fflush(stdout);
}
int main(void)
{
	static char png[300000];
	FILE *f = fopen("/argon/Library/User Pictures/PureDarwin/Sunset.png", "r");
	size_t size = f ? fread(png, 1, sizeof(png), f) : 0;

	show();
	expect("own password, the old one wrong", CALL("op", "passwd", "user", "tester", "old", "nonsense", "new", "Violet-Kettle-93"), 1, "old password is incorrect");
	expect("own password", CALL("op", "passwd", "user", "tester", "old", "first-pass", "new", "Violet-Kettle-93"), 0, NULL);
	expect("unlock", CALL("op", "check"), 0, NULL);
	expect("add with a short password", CALL("op", "add", "user", "anna", "realname", "Anna Example", "password", "abc", "admin", "0"), 1, "too short");
	expect("add with a bad name", CALL("op", "add", "user", "Anna B", "realname", "Anna Example", "password", "Copper-Lamp-51", "admin", "0"), 1, "small letter");
	expect("add", CALL("op", "add", "user", "anna", "realname", "Anna Example", "password", "Copper-Lamp-51", "admin", "0"), 0, NULL);
	expect("add again", CALL("op", "add", "user", "anna", "realname", "Anna Example", "password", "Copper-Lamp-51", "admin", "0"), 1, "taken");
	expect("the last administrator stays one", CALL("op", "admin", "user", "tester", "on", "0"), 1, "At least one");
	expect("make administrator", CALL("op", "admin", "user", "anna", "on", "1"), 0, NULL);
	show();
	expect("make standard", CALL("op", "admin", "user", "anna", "on", "0"), 0, NULL);
	expect("reset another's password", CALL("op", "passwd", "user", "anna", "new", "Marble-Train-27"), 0, NULL);
	why[0] = 0;
	pdac_item picture[] = { { "op", "picture", 0 }, { "user", "anna", 0 }, { "data", png, size } };
	expect("picture", size ? pdac_call(picture, 3, why, sizeof(why)) : -1, 0, NULL);
	expect("delete oneself", CALL("op", "delete", "user", "tester", "removehome", "0"), 1, "logged in with");
	expect("delete another with the home folder", CALL("op", "delete", "user", "other", "removehome", "1"), 0, NULL);
	show();
	expect("lock", CALL("op", "lock"), 0, NULL);
	expect("change after the lock, dialog cancelled", CALL("op", "admin", "user", "anna", "on", "1"), 1, "did not allow");
	puts("done");
	return 0;
}

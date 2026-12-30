// argon-polkit-agent - polkit's questions in this session, asked with Argon's password dialog
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// usage: argon-polkit-agent SECURITYAGENT
//
// Every program that wants an administrator's rights through polkit gets here: pkexec, package managers, the accounts in
// Settings. SecurityAgent shows who asks and for what, and hands the name and the password over on a pipe. PAM checks
// them in polkit's own root helper, this process has no rights of its own.
#define POLKIT_AGENT_I_KNOW_API_IS_SUBJECT_TO_CHANGE
#include <polkitagent/polkitagent.h>
#include <fcntl.h>
#include <glib-unix.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#define TRIES 3

typedef struct {
	GTask *task;
	char *action, *message, *cookie, *program, *about;
	GList *identities;
	int attempt;
	GPid dialog;
	guint watch, input;
	int answers;
	// name NUL password NUL
	char answer[1024];
	size_t length;
	gboolean ended;
	int status;
	PolkitAgentSession *session;
	GCancellable *cancellable;
	gulong cancelled;
} request;

typedef struct { PolkitAgentListener parent; } ArgonListener;
typedef struct { PolkitAgentListenerClass parent; } ArgonListenerClass;
G_DEFINE_TYPE(ArgonListener, argon_listener, POLKIT_AGENT_TYPE_LISTENER)

static const char *dialog_path;
static GMainLoop *loop;

static void ask(request *q);

static void finish(request *q, gboolean gained)
{
	GTask *task = q->task;
	int attempts = q->attempt;

	if (q->cancelled)
		// not g_cancellable_disconnect, which waits for the handler this may run in
		g_signal_handler_disconnect(q->cancellable, q->cancelled);
	if (q->input)
		g_source_remove(q->input);
	if (q->answers >= 0)
		close(q->answers);
	explicit_bzero(q->answer, sizeof(q->answer));
	g_clear_object(&q->session);
	g_clear_object(&q->cancellable);
	g_list_free_full(q->identities, g_object_unref);
	g_free(q->action); g_free(q->message); g_free(q->cookie); g_free(q->program); g_free(q->about);
	g_free(q);
	// polkit tells the program apart: nobody answered, or nobody answered right
	if (gained)
		g_task_return_boolean(task, TRUE);
	else
		g_task_return_new_error(task, POLKIT_ERROR, attempts >= TRIES ? POLKIT_ERROR_FAILED : POLKIT_ERROR_CANCELLED, "%s",
		                        attempts >= TRIES ? "No right name and password were given" : "The dialog was cancelled");
	g_object_unref(task);
}

static void on_request(PolkitAgentSession *session, const char *text, gboolean echo, gpointer data)
{
	request *q = data;

	(void)text;
	// the one hidden question is the password. Anything else, as a code from a phone, the dialog has no field for
	if (!echo && q->length) {
		polkit_agent_session_response(session, q->answer + strlen(q->answer) + 1);
		explicit_bzero(q->answer, sizeof(q->answer));
		q->length = 0;
	} else {
		g_printerr("argon-polkit-agent: PAM asks for more than a password, which the dialog can't\n");
		polkit_agent_session_cancel(session);
	}
}

static void on_text(PolkitAgentSession *session, const char *text, gpointer data)
{
	(void)session; (void)data;
	g_printerr("argon-polkit-agent: %s\n", text);
}

static gboolean ask_again(gpointer data)
{
	ask(data);
	return G_SOURCE_REMOVE;
}

static void on_completed(PolkitAgentSession *session, gboolean gained, gpointer data)
{
	request *q = data;

	(void)session;
	if (gained || g_cancellable_is_cancelled(q->cancellable) || ++q->attempt >= TRIES) {
		finish(q, gained);
		return;
	}
	g_clear_object(&q->session);
	g_idle_add(ask_again, q);
}

static PolkitIdentity *identity_named(request *q, const char *name)
{
	struct passwd *p = getpwnam(name);

	for (GList *l = q->identities; p && l; l = l->next)
		if (POLKIT_IS_UNIX_USER(l->data) && (uid_t)polkit_unix_user_get_uid(POLKIT_UNIX_USER(l->data)) == p->pw_uid)
			return l->data;
	return NULL;
}

// the dialog is gone and its pipe is read to the end
static void answered(request *q)
{
	PolkitIdentity *who;
	char *password = q->length ? memchr(q->answer, '\0', q->length) : NULL;

	if (!q->ended || q->input)
		return;
	if (g_cancellable_is_cancelled(q->cancellable) || q->status != 0 || !password || !memchr(password + 1, '\0', q->length - (size_t)(password + 1 - q->answer))) {
		finish(q, FALSE);
		return;
	}
	who = identity_named(q, q->answer);
	if (!who) {
		// someone who is no administrator, or nobody
		if (++q->attempt >= TRIES)
			finish(q, FALSE);
		else
			ask(q);
		return;
	}
	q->session = polkit_agent_session_new(who, q->cookie);
	g_signal_connect(q->session, "request", G_CALLBACK(on_request), q);
	g_signal_connect(q->session, "show-info", G_CALLBACK(on_text), q);
	g_signal_connect(q->session, "show-error", G_CALLBACK(on_text), q);
	g_signal_connect(q->session, "completed", G_CALLBACK(on_completed), q);
	polkit_agent_session_initiate(q->session);
}

static void on_dialog_end(GPid pid, int status, gpointer data)
{
	request *q = data;

	g_spawn_close_pid(pid);
	q->dialog = 0;
	q->ended = TRUE;
	q->status = status;
	answered(q);
}

static gboolean on_answer(int fd, GIOCondition condition, gpointer data)
{
	request *q = data;
	ssize_t n = read(fd, q->answer + q->length, sizeof(q->answer) - q->length);

	(void)condition;
	if (n > 0) {
		q->length += (size_t)n;
		return G_SOURCE_CONTINUE;
	}
	q->input = 0;
	close(q->answers);
	q->answers = -1;
	answered(q);
	return G_SOURCE_REMOVE;
}

static void dialog_child(gpointer data)
{
	int *fds = data;

	// the dialog writes to 3
	if (fds[1] == 3)
		fcntl(3, F_SETFD, 0);
	else
		dup2(fds[1], 3);
}

static void ask(request *q)
{
	char attempt[8], **env = g_get_environ();
	const char *argv[] = { dialog_path, attempt, q->program, q->about, NULL };
	struct passwd *me = getpwuid(getuid());
	int fds[2];
	GError *error = NULL;

	if (g_cancellable_is_cancelled(q->cancellable)) {
		g_strfreev(env);
		finish(q, FALSE);
		return;
	}
	snprintf(attempt, sizeof(attempt), "%d", q->attempt);
	// who most likely types: the person here if that is enough, or else the first who may
	if (!me || !identity_named(q, me->pw_name))
		for (GList *l = q->identities; l; l = l->next)
			if (POLKIT_IS_UNIX_USER(l->data) && (me = getpwuid((uid_t)polkit_unix_user_get_uid(POLKIT_UNIX_USER(l->data)))) != NULL)
				break;
	if (me) {
		char *real = g_strndup(me->pw_gecos, strcspn(me->pw_gecos, ","));

		env = g_environ_setenv(env, "PDAUTH_USER", me->pw_name, TRUE);
		env = g_environ_setenv(env, "PDAUTH_REALNAME", real, TRUE);
		g_free(real);
	}
	env = g_environ_setenv(env, "PDAUTH_MESSAGE", q->message, TRUE);
	explicit_bzero(q->answer, sizeof(q->answer));
	q->length = 0;
	q->ended = FALSE;
	if (!g_unix_open_pipe(fds, FD_CLOEXEC, NULL)) {
		g_strfreev(env);
		finish(q, FALSE);
		return;
	}
	if (!g_spawn_async_with_fds(NULL, (char **)argv, env, G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_LEAVE_DESCRIPTORS_OPEN, dialog_child, fds, &q->dialog, -1, -1, -1, &error)) {
		g_printerr("argon-polkit-agent: %s\n", error->message);
		g_error_free(error);
		close(fds[0]);
		close(fds[1]);
		g_strfreev(env);
		finish(q, FALSE);
		return;
	}
	g_strfreev(env);
	close(fds[1]);
	q->answers = fds[0];
	q->input = g_unix_fd_add(fds[0], G_IO_IN | G_IO_HUP, on_answer, q);
	q->watch = g_child_watch_add(q->dialog, on_dialog_end, q);
}

static void on_cancelled(GCancellable *cancellable, gpointer data)
{
	request *q = data;

	(void)cancellable;
	// the program that asked is gone: what runs now ends, and that ends the request
	if (q->dialog)
		kill(q->dialog, SIGTERM);
	else if (q->session)
		polkit_agent_session_cancel(q->session);
}

// the program behind a process, by its path where that may be read
static char *program_of(const char *pid)
{
	char *link, *path, *name = NULL;

	if (!pid || !*pid || strspn(pid, "0123456789") != strlen(pid))
		return g_strdup("unknown");
	link = g_strdup_printf("/proc/%s/exe", pid);
	path = g_file_read_link(link, NULL);
	g_free(link);
	if (path)
		return path;
	link = g_strdup_printf("/proc/%s/comm", pid);
	if (g_file_get_contents(link, &name, NULL, NULL))
		g_strchomp(name);
	g_free(link);
	return name && *name ? name : g_strdup("unknown");
}

static void initiate(PolkitAgentListener *listener, const char *action, const char *message, const char *icon, PolkitDetails *details,
                     const char *cookie, GList *identities, GCancellable *cancellable, GAsyncReadyCallback callback, gpointer data)
{
	request *q = g_new0(request, 1);
	const char *command = polkit_details_lookup(details, "command_line");

	(void)icon;
	q->task = g_task_new(listener, NULL, callback, data);
	q->action = g_strdup(action);
	q->message = g_strdup(message);
	q->cookie = g_strdup(cookie);
	q->program = program_of(polkit_details_lookup(details, "polkit.subject-pid"));
	// pkexec says what it will run
	q->about = command ? g_strdup_printf("%s (%s)", action, command) : g_strdup(action);
	q->identities = g_list_copy_deep(identities, (GCopyFunc)(void (*)(void))g_object_ref, NULL);
	q->answers = -1;
	q->cancellable = g_object_ref(cancellable);
	q->cancelled = g_signal_connect(cancellable, "cancelled", G_CALLBACK(on_cancelled), q);
	ask(q);
}

static gboolean initiate_finish(PolkitAgentListener *listener, GAsyncResult *result, GError **error)
{
	(void)listener;
	return g_task_propagate_boolean(G_TASK(result), error);
}

static void argon_listener_init(ArgonListener *self) { (void)self; }

static void argon_listener_class_init(ArgonListenerClass *class)
{
	POLKIT_AGENT_LISTENER_CLASS(class)->initiate_authentication = initiate;
	POLKIT_AGENT_LISTENER_CLASS(class)->initiate_authentication_finish = initiate_finish;
}

static gboolean stop(gpointer data)
{
	(void)data;
	g_main_loop_quit(loop);
	return G_SOURCE_REMOVE;
}

int main(int argc, char **argv)
{
	const char *id = g_getenv("XDG_SESSION_ID");
	PolkitSubject *session;
	PolkitAgentListener *listener;
	GError *error = NULL;
	gpointer handle;

	if (argc != 2) {
		g_printerr("usage: argon-polkit-agent SECURITYAGENT\n");
		return 2;
	}
	// passwords pass through here: no core dump, and no other program of this person may attach
	prctl(PR_SET_DUMPABLE, 0);
	dialog_path = argv[1];
	session = id && *id ? polkit_unix_session_new(id) : polkit_unix_session_new_for_process_sync(getpid(), NULL, &error);
	if (!session) {
		g_printerr("argon-polkit-agent: no login session: %s\n", error ? error->message : "none found");
		return 2;
	}
	listener = g_object_new(argon_listener_get_type(), NULL);
	handle = polkit_agent_listener_register(listener, POLKIT_AGENT_REGISTER_FLAGS_NONE, session, NULL, NULL, &error);
	if (!handle) {
		g_printerr("argon-polkit-agent: %s\n", error->message);
		return 1;
	}
	loop = g_main_loop_new(NULL, FALSE);
	g_unix_signal_add(SIGTERM, stop, NULL);
	g_unix_signal_add(SIGINT, stop, NULL);
	g_main_loop_run(loop);
	polkit_agent_listener_unregister(handle);
	return 0;
}

#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

enum { LINE = 8192, ARGS = 128, JOBS = 1024 };
typedef struct {
    char *words[ARGS * 2], **argv[ARGS];
    int count;
    bool background;
} Pipeline;

typedef struct {
    int id, count, live, stopped;
    pid_t group, pid[ARGS];
    bool paused[ARGS], saved;
    struct termios modes;
    char text[LINE];
} Job;

static Job jobs[JOBS];
static bool interactive;
static struct termios shell_modes;
static sigset_t original_mask;
static volatile sig_atomic_t interrupted;

static void notify(int sig)
{
    if (sig == SIGINT) interrupted = 1;
}

static void on(int sig, void (*fn)(int))
{
    struct sigaction sa = { .sa_handler = fn };
    sigemptyset(&sa.sa_mask);
    if (sigaction(sig, &sa, NULL) < 0) {
        perror("sigaction");
        exit(1);
    }
}

static void terminal(pid_t group)
{
    if (!interactive) return;
    while (tcsetpgrp(STDIN_FILENO, group) < 0) {
        if (errno == EINTR) continue;
        perror("tcsetpgrp");
        exit(1);
    }
}

static void setup(void)
{
    interactive = isatty(STDIN_FILENO) && tcgetpgrp(STDIN_FILENO) >= 0;
    if (interactive) {
        while (tcgetpgrp(STDIN_FILENO) != getpgrp())
            kill(-getpgrp(), SIGTTIN);
        on(SIGTTOU, SIG_IGN);
        on(SIGTTIN, SIG_IGN);
        if (getpgrp() != getpid() && setpgid(0, 0) < 0) {
            perror("setpgid");
            exit(1);
        }
        terminal(getpgrp());
        tcgetattr(STDIN_FILENO, &shell_modes);
    }
    on(SIGINT, notify);
    on(SIGQUIT, SIG_IGN);
    on(SIGTSTP, SIG_IGN);
    on(SIGCHLD, notify);
    sigset_t block;
    sigemptyset(&block);
    sigaddset(&block, SIGCHLD);
    sigaddset(&block, SIGINT);
    sigprocmask(SIG_BLOCK, &block, &original_mask);
}

/* Separate storage leaves the original line available for jobs. */
static int parse(char *s, Pipeline *p, char *out)
{
    int n = 0, words = 0;
    p->argv[0] = p->words;
    for (;;) {
        while (isspace((unsigned char)*s)) ++s;
        if (!*s || *s == '|' || *s == '&') {
            if (p->words + n == p->argv[p->count])
                return !*s && !n ? 0 : -1;
            p->words[n++] = NULL;
            ++p->count;
            if (!*s) return 1;
            if (*s++ == '&') {
                p->background = true;
                while (isspace((unsigned char)*s)) ++s;
                return *s ? -1 : 1;
            }
            if (p->count == ARGS) return -1;
            p->argv[p->count] = p->words + n;
            continue;
        }
        if (++words > ARGS) return -1;
        p->words[n++] = out;
        char quote = 0;
        while (*s) {
            char c = *s;
            if (!quote && (isspace((unsigned char)c) || c == '|' || c == '&')) break;
            ++s;
            if (c == quote) quote = 0;
            else if (!quote && (c == '\'' || c == '"')) quote = c;
            else if (c == '\\' && quote != '\'') {
                if (!*s) return -1;
                *out++ = *s++;
            } else *out++ = c;
        }
        if (quote) return -1;
        *out++ = '\0';
    }
}

static bool stopped(const Job *j)
{
    return j->live && j->live == j->stopped;
}

/* Only the shell's main thread waits for children or changes job state. */
static void collect(Job *fg)
{
    for (;;) {
        int status, flags = WUNTRACED | WCONTINUED;
        if (!fg || !fg->live || stopped(fg)) flags |= WNOHANG;
        pid_t pid = waitpid(-1, &status, flags);
        if (pid < 0 && errno == EINTR) continue;
        if (pid <= 0) return;
        for (Job *j = jobs; j < jobs + JOBS; ++j) {
            if (!j->live) continue;
            int i = 0;
            while (i < j->count && j->pid[i] != pid) ++i;
            if (i == j->count) continue;
            j->stopped -= j->paused[i];
            j->paused[i] = WIFSTOPPED(status);
            j->stopped += j->paused[i];
            if (WIFEXITED(status) || WIFSIGNALED(status)) {
                j->pid[i] = 0;
                --j->live;
            }
            break;
        }
    }
}

static void resume(Job *j)
{
    if (kill(-j->group, SIGCONT) < 0) {
        perror("SIGCONT");
        return;
    }
    memset(j->paused, 0, sizeof j->paused);
    j->stopped = 0;
}

static void foreground(Job *j, int gate)
{
    terminal(j->group);
    if (gate >= 0) close(gate);
    else {
        if (interactive && j->saved) tcsetattr(0, TCSADRAIN, &j->modes);
        resume(j);
    }
    collect(j);
    terminal(getpgrp());
    if (interactive) {
        if (stopped(j)) j->saved = tcgetattr(0, &j->modes) == 0;
        tcsetattr(0, TCSADRAIN, &shell_modes);
    }
    if (stopped(j)) printf("[%d]  Stopped  %s\n", j->id, j->text);
}

static bool builtin(char **v, bool child)
{
    if (!strcmp(*v, "exit") || !strcmp(*v, "quit")) exit(0);
    if (!strcmp(*v, "cd")) {
        const char *dir = v[1] ? v[1] : getenv("HOME");
        if (!dir) fprintf(stderr, "cd: HOME is unset\n");
        else if (chdir(dir)) perror(dir);
        return true;
    }
    if (!strcmp(*v, "jobs")) {
        for (Job *j = jobs; j < jobs + JOBS; ++j)
            if (j->live && (!child || j->group != getpgrp()))
                printf("[%d]  %s  %d  %s%s\n", j->id,
                       stopped(j) ? "Stopped" : "Running", j->group,
                       j->text, stopped(j) ? "" : " &");
        return true;
    }
    if (strcmp(*v, "fg") && strcmp(*v, "bg") && strcmp(*v, "kill")) return false;
    if (child || !v[1] || v[2]) {
        fprintf(stderr, "%s: expected one job number in the shell\n", *v);
        return true;
    }
    char *end, *id = v[1] + (v[1][0] == '%');
    long n = strtol(id, &end, 10);
    if (*end || n < 1 || n > JOBS || !jobs[n-1].live) {
        fprintf(stderr, "Invalid job number\n");
        return true;
    }
    Job *j = &jobs[n-1];
    if (!strcmp(*v, "fg")) {
        puts(j->text);
        foreground(j, -1);
    } else if (!strcmp(*v, "bg")) {
        resume(j);
        printf("[%d]  %s &\n", j->id, j->text);
    } else if (kill(-j->group, SIGTERM) == 0) {
        if (j->stopped) kill(-j->group, SIGCONT);
    } else perror("kill");
    return true;
}

static void launch(Pipeline *p, char *line)
{
    Job *j = jobs;
    while (j < jobs + JOBS && j->live) ++j;
    if (j == jobs + JOBS) {
        fprintf(stderr, "Job list full\n");
        return;
    }
    *j = (Job){ .id = (int)(j - jobs) + 1 };
    if (p->background) *strrchr(line, '&') = '\0';
    size_t len = strlen(line);
    while (len && isspace((unsigned char)line[len-1])) line[--len] = '\0';
    strcpy(j->text, line);
    int gate[2], in = -1;
    if (pipe(gate)) { perror("pipe"); return; }
    fflush(NULL);
    for (int i = 0; i < p->count; ++i) {
        int fd[2] = {-1, -1};
        if (i+1 < p->count && pipe(fd)) { perror("pipe"); goto fail; }
        pid_t pid = fork();
        if (pid == 0) {
            close(gate[1]);
            if (setpgid(0, j->group)) _exit(126);
            on(SIGINT, SIG_DFL);
            on(SIGQUIT, SIG_DFL);
            on(SIGPIPE, SIG_DFL);
            on(SIGTSTP, SIG_DFL);
            on(SIGTTIN, SIG_DFL);
            on(SIGTTOU, SIG_DFL);
            on(SIGCHLD, SIG_DFL);
            sigprocmask(SIG_SETMASK, &original_mask, NULL);
            if (in >= 0) {
                if (dup2(in, 0) < 0) _exit(126);
                close(in);
            }
            if (fd[1] >= 0) {
                if (dup2(fd[1], 1) < 0) _exit(126);
                close(fd[0]);
                close(fd[1]);
            }
            /* Wait for all group members and terminal ownership before exec. */
            char c;
            while (read(gate[0], &c, 1) < 0 && errno == EINTR) {}
            close(gate[0]);
            if (builtin(p->argv[i], true)) exit(0);
            execvp(p->argv[i][0], p->argv[i]);
            perror(p->argv[i][0]);
            _exit(127);
        }
        if (in >= 0) close(in);
        in = fd[0];
        if (fd[1] >= 0) close(fd[1]);
        if (pid < 0) { perror("fork"); goto fail; }
        if (!i) j->group = pid;
        j->pid[j->count++] = pid;
        ++j->live;
        if (setpgid(pid, j->group) < 0) { perror("setpgid"); goto fail; }
    }
    close(gate[0]);
    if (p->background) {
        close(gate[1]);
        printf("[%d]  %d\n", j->id, j->group);
    } else foreground(j, gate[1]);
    return;
fail:
    if (in >= 0) close(in);
    for (int i = 0; i < j->count; ++i) kill(j->pid[i], SIGKILL);
    close(gate[0]);
    close(gate[1]);
    collect(j);
}

/* pselect atomically unblocks SIGCHLD while waiting at the prompt. */
static bool next_line(char *line)
{
    size_t n = 0;
    for (;;) {
        collect(NULL);
        if (interrupted) {
            interrupted = 0;
            puts("");
            line[0] = 0;
            return true;
        }
        fd_set input;
        FD_ZERO(&input);
        FD_SET(0, &input);
        if (pselect(1, &input, NULL, NULL, NULL, &original_mask) < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        char c;
        ssize_t r = read(0, &c, 1);
        if (r <= 0 || c == '\n') {
            if (!r && !n) return false;
            if (n >= LINE) { fprintf(stderr, "Line too long\n"); n = 0; }
            line[n] = 0;
            return r >= 0;
        }
        if (n < LINE) line[n++] = c;
    }
}

int main(void)
{
    setup();
    for (;;) {
        char line[LINE], storage[LINE + ARGS];
        Pipeline p = {0};
        printf("CSE4100-SP-P2> ");
        fflush(stdout);
        if (!next_line(line)) break;
        int rc = parse(line, &p, storage);
        if (rc < 0) fprintf(stderr, "Syntax error or too many arguments\n");
        if (rc <= 0) continue;
        collect(NULL);
        if (p.count == 1 && !p.background && builtin(p.argv[0], false)) continue;
        launch(&p, line);
    }
    return 0;
}

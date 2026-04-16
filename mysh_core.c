#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>

#include "mysh.h"   

int is_interactive = 0;                 
static int last_status = 0; 

static const char *search_dirs[] = {
    "/usr/local/bin",
    "/usr/bin",
    "/bin",
    NULL
};

char *find_program(const char *name, char *buf, size_t bufsz)
{
    for (int i = 0; search_dirs[i]; i++) {
        int n = snprintf(buf, bufsz, "%s/%s", search_dirs[i], name);
        if (n < 0 || (size_t)n >= bufsz) continue;
        if (access(buf, X_OK) == 0)
            return buf;
    }
    return NULL;
}

int is_builtin(const char *name)
{
    return (strcmp(name, "cd")    == 0 ||
            strcmp(name, "pwd")   == 0 ||
            strcmp(name, "which") == 0 ||
            strcmp(name, "exit")  == 0);
}


int run_builtin(CommandLine *cmd, int out_fd, int *ok)
{
    char **argv = cmd->sub[0].argv;
    int    argc = cmd->sub[0].argc;

    if (argc == 0) return 0;  

    /* ---- exit ---- */
    if (strcmp(argv[0], "exit") == 0) {
        if (is_interactive)
            write(STDOUT_FILENO, "Exiting my shell.\n", 18);
        exit(EXIT_SUCCESS);
    }

    /* ---- pwd ---- */
    if (strcmp(argv[0], "pwd") == 0) {
        char buf[4096];
        if (getcwd(buf, sizeof(buf)) == NULL) {
            perror("pwd");
            *ok = 0;
        } else {
            size_t len = strlen(buf);
            buf[len]   = '\n';
            write(out_fd, buf, len + 1);
            *ok = 1;
        }
        return 1;
    }

    /* ---- cd ---- */
    if (strcmp(argv[0], "cd") == 0) {
        const char *dest;
        if (argc == 1) {
            dest = getenv("HOME");
            if (!dest) {
                write(STDERR_FILENO, "cd: HOME not set\n", 17);
                *ok = 0;
                return 1;
            }
        } else if (argc == 2) {
            dest = argv[1];
        } else {
            write(STDERR_FILENO, "cd: too many arguments\n", 23);
            *ok = 0;
            return 1;
        }
        if (chdir(dest) != 0) {
            const char *err = strerror(errno);
            write(STDERR_FILENO, "cd: ", 4);
            write(STDERR_FILENO, err, strlen(err));
            write(STDERR_FILENO, "\n", 1);
            *ok = 0;
        } else {
            *ok = 1;
        }
        return 1;
    }

    if (strcmp(argv[0], "which") == 0) {
        if (argc != 2) {
            *ok = 0;
            return 1;
        }
        const char *target = argv[1];
        if (is_builtin(target)) {
            *ok = 0;
            return 1;
        }
        char path[4096];
        if (find_program(target, path, sizeof(path)) == NULL) {
            *ok = 0;
            return 1;
        }
        size_t len = strlen(path);
        path[len]   = '\n';
        write(out_fd, path, len + 1);
        *ok = 1;
        return 1;
    }

    return 0;  
}



/* Helpers */
static int is_special(char c) { return c == '>' || c == '<' || c == '|'; }

static void strip_comment(char *line)
{
    for (char *p = line; *p; p++) {
        if (*p == '#') { *p = '\0'; return; }
    }
}


#define MAX_TOKENS 512

static int tokenize(char *line, char *tokens[], int max)
{
    int n = 0;
    char *p = line;
    while (*p) {
        /* 1. Skip whitespace */
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;

        /* 2. Check for overflow */
        if (n >= max) return -1;

        if (is_special(*p)) {
            /* 3. Handle special characters (>, <, |) */
            tokens[n++] = p;
            char *special_char_ptr = p;
            p++; 
            /* Null-terminate the special char so it's a 1-character string */
            if (*p && (*p == ' ' || *p == '\t' || !is_special(*p))) {
                /* If the next char is a space or start of a word, terminate here */
                *special_char_ptr = *special_char_ptr; // Just a placeholder
            }
            /* We must null-terminate the operator to separate it from the next word */
            char next = *p;
            *p = '\0'; 
            if (next != '\0') p++; // Move to next char if not at end
            
            /* Re-adjust p to the actual next start of a word if we jumped over a space */
            if (next == ' ' || next == '\t') {
                while (*p == ' ' || *p == '\t') p++;
            } else if (next != '\0') {
                /* If there was no space (e.g., ">file"), we need to back up 
                   so the next loop iteration picks up the "f" */
                p--; 
                *p = next; 
            }
        } else {
            /* 4. Handle regular words */
            tokens[n++] = p;
            while (*p && *p != ' ' && *p != '\t' && !is_special(*p)) p++;
            if (*p) {
                char next = *p;
                *p = '\0';
                p++;
                /* If we hit a special char without a space, back up so 
                   the next iteration sees the special char */
                if (is_special(next)) p--; 
            }
        }
    }
    return n;
}


int parse_command(char *line, CommandLine *cmd)
{
    memset(cmd, 0, sizeof(*cmd));

    strip_comment(line);

    char linecopy[MAX_LINE];
    strncpy(linecopy, line, MAX_LINE - 1);
    linecopy[MAX_LINE - 1] = '\0';

    char *tokens[MAX_TOKENS];
    int ntok = tokenize(linecopy, tokens, MAX_TOKENS);
    if (ntok < 0) {
        write(STDERR_FILENO, "mysh: too many tokens\n", 22);
        return 0;
    }
    if (ntok == 0) {
        cmd->nsub = 0;
        return 1;
    }

    int sub = 0;
    cmd->nsub = 1;

    for (int i = 0; i < ntok; i++) {
        if (tokens[i][0] == '|' && tokens[i][1] == '\0')
            cmd->nsub++;
    }
    if (cmd->nsub > MAX_SUBCMDS) {
        write(STDERR_FILENO, "mysh: too many pipe stages\n", 27);
        return 0;
    }

    /* Initialise sub-commands */
    for (int s = 0; s < cmd->nsub; s++) {
        cmd->sub[s].argc     = 0;
        cmd->sub[s].argv     = NULL;
        cmd->sub[s].infile   = NULL;
        cmd->sub[s].outfile  = NULL;
    }

    sub = 0;
    char **av = NULL;
    int    ac = 0, avcap = 0;

#define AV_PUSH(tok)  do { \
        if (ac + 1 >= avcap) { \
            avcap = avcap ? avcap * 2 : 8; \
            av = realloc(av, avcap * sizeof(char *)); \
            if (!av) { perror("realloc"); exit(1); } \
        } \
        av[ac++] = strdup(tok); \
    } while (0)

    for (int i = 0; i < ntok; i++) {
        char *tok = tokens[i];

        if (tok[0] == '|' && tok[1] == '\0') {
            if (ac == 0) {
                write(STDERR_FILENO, "mysh: syntax error near '|'\n", 28);
                for (int j = 0; j < ac; j++) free(av[j]);
                free(av);
                return 0;
            }
            av[ac] = NULL;
            cmd->sub[sub].argv = av;
            cmd->sub[sub].argc = ac;
            av = NULL; ac = 0; avcap = 0;
            sub++;
            continue;
        }

        if (tok[0] == '<' && tok[1] == '\0') {
            if (i + 1 >= ntok || is_special(tokens[i+1][0])) {
                write(STDERR_FILENO, "mysh: syntax error near '<'\n", 28);
                for (int j = 0; j < ac; j++) free(av[j]);
                free(av);
                return 0;
            }
            cmd->sub[sub].infile = strdup(tokens[++i]);
            continue;
        }

        if (tok[0] == '>' && tok[1] == '\0') {
            if (i + 1 >= ntok || is_special(tokens[i+1][0])) {
                write(STDERR_FILENO, "mysh: syntax error near '>'\n", 28);
                for (int j = 0; j < ac; j++) free(av[j]);
                free(av);
                return 0;
            }
            cmd->sub[sub].outfile = strdup(tokens[++i]);
            continue;
        }

        AV_PUSH(tok);
    }

    if (ac == 0 && cmd->nsub > 1) {
        write(STDERR_FILENO, "mysh: syntax error: trailing '|'\n", 33);
        free(av);
        return 0;
    }
    if (ac > 0 || cmd->nsub == 1) {
        if (av) av[ac] = NULL;
        cmd->sub[sub].argv = av;
        cmd->sub[sub].argc = ac;
    }

#undef AV_PUSH

    return 1;
}

void free_command(CommandLine *cmd)
{
    for (int s = 0; s < cmd->nsub; s++) {
        SubCommand *sc = &cmd->sub[s];
        if (sc->argv) {
            for (int i = 0; i < sc->argc; i++)
                free(sc->argv[i]);
            free(sc->argv);
        }
        free(sc->infile);
        free(sc->outfile);
    }
    memset(cmd, 0, sizeof(*cmd));
}

static void print_prompt(void)
{
    char cwd[4096];
    if (getcwd(cwd, sizeof(cwd)) == NULL) {
        write(STDOUT_FILENO, "$ ", 2);
        return;
    }

    const char *home = getenv("HOME");
    char prompt[4096 + 4];

    if (home && strncmp(cwd, home, strlen(home)) == 0) {
        size_t hlen = strlen(home);
        snprintf(prompt, sizeof(prompt), "~%s$ ", cwd + hlen);
    } else {
        snprintf(prompt, sizeof(prompt), "%s$ ", cwd);
    }

    write(STDOUT_FILENO, prompt, strlen(prompt));
}

static void report_status(int status)
{
    if (status == 0) return;  
    char buf[256];
    if (WIFEXITED(status)) {
        int code = WEXITSTATUS(status);
        if (code != 0) {
            int n = snprintf(buf, sizeof(buf), "Exited with status %d\n", code);
            write(STDOUT_FILENO, buf, n);
        }
    } else if (WIFSIGNALED(status)) {
        int sig = WTERMSIG(status);
        const char *sigstr = strsignal(sig);
        int n = snprintf(buf, sizeof(buf), "Terminated by signal %d: %s\n",
                         sig, sigstr ? sigstr : "unknown");
        write(STDOUT_FILENO, buf, n);
    }
}


void shell_loop(void)
{
    char    buf[READ_BUF];      
    char    line[MAX_LINE];     
    int     llen = 0;           
    ssize_t nr;

    if (is_interactive) {
        write(STDOUT_FILENO, "Welcome to my shell!\n", 21);
        print_prompt();
    }

    for (;;) {
        nr = read(STDIN_FILENO, buf, sizeof(buf));

        if (nr < 0) {
            if (errno == EINTR) continue;  /* interrupted by signal, retry */
            perror("read");
            break;
        }
        if (nr == 0) {
            if (llen > 0) {
                line[llen] = '\0';
                goto dispatch;
            }
            break;
        }

        for (ssize_t i = 0; i < nr; i++) {
            char c = buf[i];

            if (c == '\n') {
                line[llen] = '\0';
                goto dispatch;
            }

            if (llen < MAX_LINE - 1) {
                line[llen++] = c;
            }
            continue;

dispatch:;
            CommandLine cmd;
            if (!parse_command(line, &cmd)) {
                last_status = 1;
            } else if (cmd.nsub == 0 || cmd.sub[0].argc == 0) {
            } else {
                char *name = cmd.sub[0].argv[0];

                if (cmd.nsub == 1 && is_builtin(name)) {
                    int ok = 0;
                    run_builtin(&cmd, STDOUT_FILENO, &ok);
                    last_status = ok ? 0 : 1;
                } else {
                    
                    int raw = execute_pipeline(&cmd);
                    last_status = raw;
                    if (is_interactive)
                        report_status(raw);
                }
            }

            free_command(&cmd);

            llen = 0;

            if (is_interactive) {
                print_prompt();
            }

        }
    }

    if (is_interactive)
        write(STDOUT_FILENO, "Exiting my shell.\n", 18);
}

int main(int argc, char *argv[])
{
    if (argc > 2) {
        write(STDERR_FILENO, "Usage: mysh [script]\n", 21);
        return EXIT_FAILURE;
    }

    if (argc == 2) {
        int fd = open(argv[1], O_RDONLY);
        if (fd < 0) {
            perror(argv[1]);
            return EXIT_FAILURE;   
        }
        if (dup2(fd, STDIN_FILENO) < 0) {
            perror("dup2");
            return EXIT_FAILURE;
        }
        close(fd);
        is_interactive = 0;
    } else {
        is_interactive = isatty(STDIN_FILENO);
    }

    shell_loop();
    return EXIT_SUCCESS;
}

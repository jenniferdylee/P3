// executor.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <dirent.h>
#include "mysh.h" 

static char* resolve_path(char* cmd) {
    if (cmd == NULL) return NULL;

    if (strchr(cmd, '/') != NULL) {
        if (access(cmd, X_OK) == 0) return strdup(cmd);
        return NULL;
    }

    const char* dirs[] = {"/usr/local/bin", "/usr/bin", "/bin"};
    char path[1024];

    for (int i = 0; i < 3; i++) {
        snprintf(path, sizeof(path), "%s/%s", dirs[i], cmd);
        if (access(path, X_OK) == 0) {
            return strdup(path);
        }
    }
    return NULL;
}

static int match_wildcard(const char *pattern, const char *filename) {
    if (pattern[0] == '*' && filename[0] == '.') {
        return 0; 
    }

    const char *star = strchr(pattern, '*');
    if (!star) return strcmp(pattern, filename) == 0;

    int prefix_len = star - pattern;
    int suffix_len = strlen(star + 1);
    int filename_len = strlen(filename);

    if (filename_len < prefix_len + suffix_len) return 0;
    if (strncmp(pattern, filename, prefix_len) != 0) return 0;
    
    if (strcmp(star + 1, filename + filename_len - suffix_len) != 0) return 0;

    return 1;
}

static char** expand_wildcards(char **original_argv) {
    if (!original_argv || !original_argv[0]) return NULL;

    int capacity = 16;
    int count = 0;
    char **new_argv = malloc(capacity * sizeof(char*));

    for (int i = 0; original_argv[i] != NULL; i++) {
        char *token = original_argv[i];

        if (strchr(token, '*')) {
            DIR *dir = opendir(".");
            struct dirent *entry;
            int matches = 0;

            if (dir) {
                while ((entry = readdir(dir)) != NULL) {
                    if (match_wildcard(token, entry->d_name)) {
                        if (count >= capacity - 1) {
                            capacity *= 2;
                            new_argv = realloc(new_argv, capacity * sizeof(char*));
                        }
                        new_argv[count++] = strdup(entry->d_name);
                        matches++;
                    }
                }
                closedir(dir);
            }

            if (matches == 0) {
                if (count >= capacity - 1) {
                    capacity *= 2;
                    new_argv = realloc(new_argv, capacity * sizeof(char*));
                }
                new_argv[count++] = strdup(token);
            }
        } else {
            if (count >= capacity - 1) {
                capacity *= 2;
                new_argv = realloc(new_argv, capacity * sizeof(char*));
            }
            new_argv[count++] = strdup(token);
        }
    }
    new_argv[count] = NULL;
    return new_argv;
}

static void handle_redirection(SubCommand *cmd) {

    if (cmd->infile != NULL) {
        int fd_in = open(cmd->infile, O_RDONLY);
        if (fd_in < 0) {
            perror("mysh: error opening input file");
            exit(EXIT_FAILURE); 
        }
        dup2(fd_in, STDIN_FILENO); 
        close(fd_in);
    } else if (!is_interactive) {

        int fd_null = open("/dev/null", O_RDONLY);
        if (fd_null >= 0) {
            dup2(fd_null, STDIN_FILENO);
            close(fd_null);
        }
    }

    if (cmd->outfile != NULL) {
        int fd_out = open(cmd->outfile, O_WRONLY | O_CREAT | O_TRUNC, 0640);
        if (fd_out < 0) {
            perror("mysh: error opening output file");
            exit(EXIT_FAILURE); 
        }
        dup2(fd_out, STDOUT_FILENO); // Redefine file 1 [cite: 130]
        close(fd_out);
    }
}

int execute_pipeline(CommandLine *cmd) {
    if (cmd == NULL || cmd->nsub == 0) return 0;

    int prev_pipe_read = -1;
    pid_t last_pid = -1;

    for (int i = 0; i < cmd->nsub; i++) {
        int p[2];
        if (i < cmd->nsub - 1) {
            if (pipe(p) < 0) {
                perror("mysh: pipe failed");
                return 1; 
            }
        }

        pid_t pid = fork();
        if (pid < 0) {
            perror("mysh: fork failed");
            return 1;
        }

        if (pid == 0) { 
            if (prev_pipe_read != -1) {
                dup2(prev_pipe_read, STDIN_FILENO);
                close(prev_pipe_read);
            }

            if (i < cmd->nsub - 1) {
                dup2(p[1], STDOUT_FILENO);
                close(p[1]);
                close(p[0]); 
            }

            handle_redirection(&cmd->sub[i]);

            char **final_argv = expand_wildcards(cmd->sub[i].argv);
            
            if (final_argv == NULL || final_argv[0] == NULL) {
                exit(EXIT_SUCCESS); 
            }

            char *exec_path = resolve_path(final_argv[0]);
            if (!exec_path) {
                fprintf(stderr, "%s: Command not found\n", final_argv[0]);
                exit(127);
            }

            execv(exec_path, final_argv);
            perror("mysh: execv failed"); 
            exit(EXIT_FAILURE);
            
        } else { 
            last_pid = pid;
            if (prev_pipe_read != -1) close(prev_pipe_read); 
            if (i < cmd->nsub - 1) {
                close(p[1]); 
                prev_pipe_read = p[0]; 
            }
        }
    }
    int status = 0;
    if (last_pid > 0) {
        waitpid(last_pid, &status, 0);
    }

    while (wait(NULL) > 0);

    return status;
}

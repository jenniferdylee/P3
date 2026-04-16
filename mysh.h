
#ifndef MYSH_H
#define MYSH_H

#include <stddef.h>

#define MAX_LINE    4096   
#define READ_BUF    512    
#define MAX_SUBCMDS 64         


typedef struct {
    char **argv;
    int    argc;
    char  *infile;
    char  *outfile;
} SubCommand;


typedef struct {
    SubCommand sub[MAX_SUBCMDS];
    int        nsub;
} CommandLine;


int  parse_command(char *line, CommandLine *cmd);

void free_command(CommandLine *cmd);


int  run_builtin(CommandLine *cmd, int out_fd, int *ok);

int  is_builtin(const char *name);

char *find_program(const char *name, char *buf, size_t bufsz);

extern int is_interactive;


int execute_pipeline(CommandLine *cmd);

#endif 

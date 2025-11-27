#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>
#include "../include/command.h"
#include "../include/builtin.h"

// ======================= requirement 2.3 =======================
/**
 * @brief 
 * Redirect command's stdin and stdout to the specified file descriptor
 * If you want to implement ( < , > ), use "in_file" and "out_file" included the cmd_node structure
 * If you want to implement ( | ), use "in" and "out" included the cmd_node structure.
 *
 * @param p cmd_node structure
 * 
 */
/*
Implementation redirection (> or <) operation: 
1. Open the file that needs to be redirected
2. Use dup2() to redirect the stdin and stdout of the process

Implementation pipe ( | ) operation :
1. Use pipe() and fork() to point the file descriptor to read and write respectively
2. Close unused file descriptors
3. Use dup2() to redirect stdin and stdout
*/
void redirection(struct cmd_node *p){
	// input redirection '<'
	if(p->in_file != NULL){
		int fd_in = open(p->in_file, O_RDONLY);

		if(fd_in < 0){ // open file failed
			perror("redirection input");
			exit(EXIT_FAILURE);
		}
		dup2(fd_in, STDIN_FILENO);
        close(fd_in);
	}else if(p->in != STDIN_FILENO){ 
		// if pipe input is not default 0 代表是從 Pipe 讀取
		dup2(p->in, STDIN_FILENO);
        close(p->in);
	}

	// output redirection '>'
	if(p->out_file != NULL){
		int fd_out = open(p->out_file, O_WRONLY | O_CREAT | O_TRUNC, 0644);

		if(fd_out < 0){
			perror("redirection output");
			exit(EXIT_FAILURE);
		}
		dup2(fd_out, STDOUT_FILENO);
        close(fd_out);
	}else if(p->out != STDOUT_FILENO){ 
		// if pipe output is not default 1 代表要寫入 Pipe
		dup2(p->out, STDOUT_FILENO);
        close(p->out);
	}
}
// ===============================================================

// ======================= requirement 2.2 =======================
/**
 * @brief 
 * Execute external command
 * The external command is mainly divided into the following two steps:
 * 1. Call "fork()" to create child process
 * 2. Call "execvp()" to execute the corresponding executable file
 * @param p cmd_node structure
 * @return int 
 * Return execution status
 */
int spawn_proc(struct cmd_node *p)
{
	// 如果 stdin 已經結束，代表 read_line 回傳的是垃圾，Shell 應該立即終止
    if (feof(stdin) || ferror(stdin)) {
        exit(0);
    }
	// no execution if if args[0] empty
    if (p->args == NULL || p->args[0] == NULL) {
        return 1; 
    }

	pid_t pid = fork();

	if(pid < 0){ // fork failed
		perror("fork");
		return 1;
	}else if(pid == 0){ 
		// child process
		redirection(p);
		execvp(p->args[0], p->args); // execute external instructions

		// if execvp comes back means execution failed
		perror("execvp"); 
		exit(EXIT_FAILURE);
	}else{
		// parent process, wait for child process to finish exeucuting
		int status;
		waitpid(pid, &status, 0);
	}

  	return 1; // continue the shell loop
}
// ===============================================================


// ======================= requirement 2.4 =======================
/**
 * @brief 
 * Use "pipe()" to create a communication bridge between processes
 * Call "spawn_proc()" in order according to the number of cmd_node
 * @param cmd Command structure  
 * @return int
 * Return execution status 
 */
int fork_cmd_node(struct cmd *cmd){
	// 如果 stdin 已經結束，代表 read_line 回傳的是垃圾，Shell 應該立即終止
    if (feof(stdin) || ferror(stdin)) {
        exit(0);
    }
	
	struct cmd_node *fix_curr = cmd->head;
	while(fix_curr != NULL) {
        if (fix_curr != cmd->head) { // head 已經是乾淨的，只修後面的
            fix_curr->in = 0;
            fix_curr->out = 1;
            fix_curr->in_file = NULL;  // Pipe 的中間節點不該有 input redirection
            fix_curr->out_file = NULL; // 強制歸零，避免垃圾指標導致 crash
        }
        fix_curr = fix_curr->next;
    }

	struct cmd_node *curr = cmd->head;
	
	//建立所有的 pipe 然後 fork, 最後再 wait
	while(curr != NULL){
		// skip if instruction is empty
        if (curr->args == NULL || curr->args[0] == NULL) {
            curr = curr->next;
            continue;
        }

		// if it's not the last inst. -> build pipe to link the next one
		if(curr->next != NULL){ 
			int pipefd[2];
			if(pipe(pipefd) < 0){
				perror("pipe");
				return 1;
			}
			curr->out = pipefd[1]; // 寫入 pipe write end (1)
			curr->next->in = pipefd[0]; // 從 pipe read end (0) 讀下一個指令
		}

		pid_t pid = fork();
		if(pid < 0){
			perror("fork pipe");
			return 1;
		}else if(pid == 0){
			// child process
			redirection(curr);

			// the dup2 and close are already done in redirection()

			// check if it's built-in command
			execvp(curr->args[0], curr->args);
			perror("execvp pipe");
			exit(EXIT_FAILURE);
		}else{
			// parent process: close both ends of used pipe
			if(curr->in != STDIN_FILENO){
				close(curr->in);
			}
			if(curr->out != STDOUT_FILENO){
				close(curr->out);
			}
		}
		
		curr = curr->next;
	}

	// wait for all child process finish
	for(int i = 0; i <= cmd->pipe_num; i++){
		wait(NULL);
	}

	return 1;
}
// ===============================================================


void shell(){
	while (1) {
		printf(">>> $ ");
        char *buffer = read_line();
        if (buffer == NULL)
            continue;

		struct cmd *cmd = split_line(buffer);
		int status = -1;
		struct cmd_node *temp = cmd->head;
		
		if(temp->next == NULL){
			status = searchBuiltInCommand(temp);
			if (status != -1){
				int in = dup(STDIN_FILENO), out = dup(STDOUT_FILENO);
				if((in == -1) | (out == -1))
					perror("dup");
				redirection(temp);
				status = execBuiltInCommand(status,temp);

				// recover shell stdin and stdout
				if (temp->in_file)  dup2(in, 0);
				if (temp->out_file){
					dup2(out, 1);
				}
				close(in);
				close(out);
			}
			else{
				//external command
				status = spawn_proc(cmd->head);
			}
		}
		// There are multiple commands ( | )
		else{
			
			status = fork_cmd_node(cmd);
		}
		// free space
		while (cmd->head) {
			
			struct cmd_node *temp = cmd->head;
      		cmd->head = cmd->head->next;
			free(temp->args);
   	    	free(temp);
   		}
		free(cmd);
		free(buffer);
		
		if (status == 0)
			break;
	}
}

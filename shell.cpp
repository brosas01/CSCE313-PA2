#include <iostream>

#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cstring>
#include <sstream> 

#include <vector>
#include <string>
#include <fcntl.h>  // for open(), O_RDONLY, O_WRONLY, O_CREAT, O_TRUNC

#include "Tokenizer.h"

// all the basic colours for a shell prompt
#define RED     "\033[1;31m"
#define GREEN	"\033[1;32m"
#define YELLOW  "\033[1;33m"
#define BLUE	"\033[1;34m"
#define WHITE	"\033[1;37m"
#define NC      "\033[0m"

using namespace std;

vector<string> splitByDoubleAmpersand(const string& input) {
    vector<string> segments;
    size_t start = 0;
    size_t pos;

    while ((pos = input.find("&&", start)) != string::npos) {
        string segment = input.substr(start, pos - start);
        segment.erase(0, segment.find_first_not_of(" \t"));
        segment.erase(segment.find_last_not_of(" \t") + 1);
        if (!segment.empty()) {
            segments.push_back(segment);
        }
        start = pos + 2;
    }

    // Add final segment
    string last = input.substr(start);
    last.erase(0, last.find_first_not_of(" \t"));
    last.erase(last.find_last_not_of(" \t") + 1);
    if (!last.empty()) {
        segments.push_back(last);
    }

    return segments;
}

int main () {
    signal(SIGCHLD, SIG_IGN);  // Automatically reap background children
    for (;;) {
        // ==== USER PROMPT ====
            // need date/time, username, and absolute path to current dir
        // Get username
        char* username = getenv("USER");
        // Get current time
        time_t now = time(0);
        char* dt = ctime(&now);
        dt[strlen(dt) - 1] = '\0'; // remove trailing newline
        // Get current working directory
        char cwd[1024];
        getcwd(cwd, sizeof(cwd));
        // Print prompt: format must match test expectations
        cout << YELLOW << username << " " << dt << " " << ":" << cwd << "$" << NC << " ";

        // get user inputted command
        string input;
        if (!getline(cin, input)) {
            // If input stream is closed (e.g., via <<<), exit cleanly
            cout << RED << "Shell input closed. Exiting..." << NC << endl;
            break;
        }

        if (input == "exit") {  // print exit message and break out of infinite loop
            cout << RED << "Now exiting shell..." << endl << "Goodbye" << NC << endl;
            break;
        }

        // === Split input by && to support command chaining ===
        vector<string> segments = splitByDoubleAmpersand(input);
        for (const string& segment : segments) {
            
            // get tokenized commands from user input
            Tokenizer tknr(segment);
            if (tknr.hasError()) {  // continue to next prompt if input had an error
                continue;
            }

            int num_cmds = tknr.commands.size();
            int pipefd[2];
            int prev_read = -1;

            vector<pid_t> foregroundPIDs;
            
            // === Loop through all parsed commands (handles pipes) ===
            for (int i = 0; i < num_cmds; ++i) {
                Command* cmd = tknr.commands.at(i);
                bool isBackground = cmd->isBackground();
                
                // Create pipe if not last command
                if (i < num_cmds - 1) {
                    if (pipe(pipefd) < 0) {
                        perror("pipe");
                        exit(2);
                    }
                }

                // Fork to create child 
                pid_t pid = fork();
                if (pid < 0) {  // error check
                    perror("fork");
                    exit(2);
                }

                if (pid == 0) {  // If child, exec to run command 

                    // ==== Input/Output redirection ====

                    // Input Redirection (only for first command)
                    if (i == 0 && cmd->hasInput()) {
                        int fd_in = open(cmd->in_file.c_str(), O_RDONLY);
                        if (fd_in < 0) {
                            perror("open input file");
                            exit(2);
                        }
                        dup2(fd_in, STDIN_FILENO);
                        close(fd_in);
                    } else if (i > 0) { // Pipe input redirection 
                        dup2(prev_read, STDIN_FILENO);
                        close(prev_read);
                    }

                    // Output Redirection (only for last command)
                    if (i == (num_cmds - 1) && cmd->hasOutput()) {
                        int fd_out = open(cmd->out_file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
                        if (fd_out < 0) {
                            perror("open output file");
                            exit(2);
                        }
                        dup2(fd_out, STDOUT_FILENO);
                        close(fd_out);
                    } else if (i < num_cmds - 1) { // Pipe output redirection
                        close(pipefd[0]); // close unused read end
                        dup2(pipefd[1], STDOUT_FILENO);
                        close(pipefd[1]);
                    }

                    
                    // Build args array 
                    vector<string>& argList = cmd->args;
                    char ** args = new char*[argList.size()+1];
                    for (size_t i = 0; i < argList.size(); ++i) {
                        args[i] = (char*) argList[i].c_str();
                    }
                    args[argList.size()] = nullptr;
                    
                    //  Execute command 
                    if (execvp(args[0], args) < 0) {  // error check
                        delete[] args;
                        perror("execvp");
                        exit(2);
                    }
                }
                // Parent process
                if (!isBackground) {
                    foregroundPIDs.push_back(pid);
                }
                if (i > 0) close(prev_read); // close previous read end
                if (i < num_cmds - 1) {
                    close(pipefd[1]); // close write end
                    prev_read = pipefd[0]; // save read end for next command
                }
                
            }
            // Wait for all children
            for (pid_t pid : foregroundPIDs) {
                int status;
                waitpid(pid, &status, 0);
            }
        }
    }
}
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <stdio.h> // pour printf
#include <arpa/inet.h>

typedef struct s_client {
    int fd;
    int id;
    char *buf;
    int buf_size;
} t_client;

t_client *clients = NULL;
int max_clients = 0;
int next_id = 0;
int max_fd = 0;

void fatal_error(void) {
    write(2, "Fatal error\n", 12);
    exit(1);
}

void send_to_all_except(int except_fd, char *msg) {
    int len = strlen(msg);
    if (clients) {
        for (int i = 0; i < max_clients; i++) {
            if (clients[i].fd != -1 && clients[i].fd != except_fd) {
                send(clients[i].fd, msg, len, 0);
            }
        }
    }
}

void send_to_all(char *msg) {
    send_to_all_except(-1, msg);
}

int add_client(int fd) {
    if (clients) {
        for (int i = 0; i < max_clients; i++) {
            if (clients[i].fd == -1) {
                clients[i].fd = fd;
                clients[i].id = next_id++;
                clients[i].buf = NULL;
                clients[i].buf_size = 0;
                if (fd > max_fd)
                    max_fd = fd;
                return i;
            }
        }
    }
    
    t_client *new_clients = realloc(clients, sizeof(t_client) * (max_clients + 1));
    if (!new_clients)
        fatal_error();
    clients = new_clients;
    clients[max_clients].fd = fd;
    clients[max_clients].id = next_id++;
    clients[max_clients].buf = NULL;
    clients[max_clients].buf_size = 0;
    if (fd > max_fd)
        max_fd = fd;
    return max_clients++;
}

void recalculate_max_fd(int sockfd) {
    max_fd = sockfd;
    if (clients) {
        for (int i = 0; i < max_clients; i++) {
            if (clients[i].fd != -1 && clients[i].fd > max_fd)
                max_fd = clients[i].fd;
        }
    }
}

void remove_client(int idx, int sockfd) {
    char msg[100];
    sprintf(msg, "server: client %d just left\n", clients[idx].id);
    close(clients[idx].fd);
    if (clients[idx].buf)
        free(clients[idx].buf);
    clients[idx].fd = -1;
    clients[idx].buf = NULL;
    clients[idx].buf_size = 0;
    send_to_all(msg);
    recalculate_max_fd(sockfd);
}

void broadcast_message(int idx) {
    char *buf = clients[idx].buf;
    char msg[1000000];
    int msg_pos = 0;
    
    for (int i = 0; i < clients[idx].buf_size; i++) {
        if (i == 0 || buf[i - 1] == '\n') {
            msg_pos += sprintf(msg + msg_pos, "client %d: ", clients[idx].id);
        }
        msg[msg_pos++] = buf[i];
    }
    msg[msg_pos] = '\0';
    
    send_to_all_except(clients[idx].fd, msg);
    
    free(clients[idx].buf);
    clients[idx].buf = NULL;
    clients[idx].buf_size = 0;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        write(2, "Wrong number of arguments\n", 26);
        return 1;
    }
    
    int port = atoi(argv[1]);
    int sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0)
        fatal_error();
    
    int opt = 1;
    if (setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0)
        fatal_error();
    
    max_fd = sockfd;
    
    struct sockaddr_in addr;
    bzero(&addr, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(0x7f000001); // 127.0.0.1
    addr.sin_port = htons(port);
    
    if (bind(sockfd, (struct sockaddr *)&addr, sizeof(addr)) < 0)
        fatal_error();
    
    if (listen(sockfd, 10) < 0)
        fatal_error();
    
    fd_set read_fds, write_fds, current_fds;
    FD_ZERO(&current_fds);
    FD_SET(sockfd, &current_fds);
    
    while (1) {
        read_fds = current_fds;
        write_fds = current_fds;
        
        int ret = select(max_fd + 1, &read_fds, &write_fds, NULL, NULL);
        if (ret < 0)
            continue;
        
        // Check for new connections
        if (FD_ISSET(sockfd, &read_fds)) {
            int client_fd = accept(sockfd, NULL, NULL);
            if (client_fd >= 0) {
                int idx = add_client(client_fd);
                FD_SET(client_fd, &current_fds);
                if (client_fd > max_fd)
                    max_fd = client_fd;
                char msg[100];
                sprintf(msg, "server: client %d just arrived\n", clients[idx].id);
                send_to_all_except(client_fd, msg);
            }
        }
        
        // Check existing clients
        if (clients) {
            for (int i = 0; i < max_clients; i++) {
                if (clients[i].fd != -1) {
                    if (FD_ISSET(clients[i].fd, &read_fds)) {
                        char buf[1024];
                        int bytes = recv(clients[i].fd, buf, sizeof(buf), 0);
                        
                        if (bytes <= 0) {
                            FD_CLR(clients[i].fd, &current_fds);
                            remove_client(i, sockfd);
                        } else {
                            char *new_buf = realloc(clients[i].buf, clients[i].buf_size + bytes);
                            if (!new_buf)
                                fatal_error();
                            clients[i].buf = new_buf;
                            memcpy(clients[i].buf + clients[i].buf_size, buf, bytes);
                            clients[i].buf_size += bytes;

                            // Check if message contains newline
                            if (strstr(clients[i].buf, "\n")) {
                                broadcast_message(i);
                            }
                        }
                    }
                }
            }
        }
    }
    free(clients);
    close(sockfd);
    return 0;
}

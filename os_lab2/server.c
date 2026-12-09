#define _GNU_SOURCE

#include <arpa/inet.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

static volatile sig_atomic_t got_sighup = 0;

static void handle_sighup(int sig)
{
    (void)sig;
    got_sighup = 1;
}

static int open_listener(unsigned short port)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        perror("socket");
        return -1;
    }

    int reuse = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
        perror("setsockopt");
        close(fd);
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(fd);
        return -1;
    }

    if (listen(fd, SOMAXCONN) < 0) {
        perror("listen");
        close(fd);
        return -1;
    }

    if (fd >= FD_SETSIZE) {
        fprintf(stderr, "Listener fd %d is too large for fd_set\n", fd);
        close(fd);
        return -1;
    }

    return fd;
}

static int serve(int listener, const sigset_t *wait_mask)
{
    int client = -1;
    char buffer[4096];

    for (;;) {
        if (got_sighup) {
            got_sighup = 0;
            puts("Received SIGHUP");
        }

        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(listener, &read_fds);

        if (client >= 0)
            FD_SET(client, &read_fds);

        int nfds = (client > listener ? client : listener) + 1;

        int ready = pselect(nfds, &read_fds, NULL, NULL, NULL, wait_mask);

        if (ready < 0) {
            if (errno == EINTR) {
                if (got_sighup) {
                    got_sighup = 0;
                    puts("Received SIGHUP");
                }
                continue;
            }
            perror("pselect");
            break;
        }

        if (got_sighup) {
            got_sighup = 0;
            puts("Received SIGHUP");
        }

        if (client >= 0 && FD_ISSET(client, &read_fds)) {
            ssize_t received = recv(client, buffer, sizeof(buffer), 0);

            if (received > 0) {
                printf("Received %zd bytes\n", received);
            } else if (received == 0) {
                puts("Client disconnected");
                close(client);
                client = -1;
            } else {
                if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                    perror("recv");
                    close(client);
                    client = -1;
                }
            }
        }

        if (FD_ISSET(listener, &read_fds)) {
            for (;;) {
                int incoming = accept4(listener, NULL, NULL, SOCK_NONBLOCK);

                if (incoming < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK)
                        break;
                    if (errno == EINTR || errno == ECONNABORTED)
                        continue;
                    perror("accept4");
                    goto cleanup;
                }

                if (incoming >= FD_SETSIZE) {
                    close(incoming);
                    continue;
                }

                if (client < 0) {
                    client = incoming;
                    puts("New connection accepted");
                } else {
                    close(incoming);
                    puts("New connection closed");
                }
            }
        }
    }

cleanup:
    if (client >= 0)
        close(client);

    return EXIT_FAILURE;
}

int main(int argc, char **argv)
{
    long port = 8080;

    if (argc == 2) {
        char *end = NULL;
        port = strtol(argv[1], &end, 10);
        if (end == NULL || *end != '\0' || port < 1 || port > 65535)
            port = 0;
    }

    if (argc > 2 || port == 0) {
        fprintf(stderr, "Usage: %s [port 1..65535]\n", argv[0]);
        return EXIT_FAILURE;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_sighup;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    if (sigaction(SIGHUP, &sa, NULL) < 0) {
        perror("sigaction");
        return EXIT_FAILURE;
    }

    sigset_t block_mask;
    sigset_t original_mask;
    sigset_t wait_mask;

    sigemptyset(&block_mask);
    sigaddset(&block_mask, SIGHUP);

    if (sigprocmask(SIG_BLOCK, &block_mask, &original_mask) < 0) {
        perror("sigprocmask");
        return EXIT_FAILURE;
    }

    wait_mask = original_mask;
    sigdelset(&wait_mask, SIGHUP);

    setvbuf(stdout, NULL, _IOLBF, 0);

    int listener = open_listener((unsigned short)port);
    if (listener < 0)
        return EXIT_FAILURE;

    printf("Listening on port %ld (PID %ld)\n", port, (long)getpid());

    int status = serve(listener, &wait_mask);

    close(listener);
    sigprocmask(SIG_SETMASK, &original_mask, NULL);

    return status;
}
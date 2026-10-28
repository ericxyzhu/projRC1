#include "packet-format.h"
#include <arpa/inet.h>
#include <limits.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int main(int argc, char *argv[]) {
  char *file_name = argv[1];
  int port = atoi(argv[2]);

  FILE *file = fopen(file_name, "w");
  if (!file) {
    perror("fopen");
    exit(EXIT_FAILURE);
  }

  // Prepare server socket.
  int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
  if (sockfd == -1) {
    perror("socket");
    exit(EXIT_FAILURE);
  }

  // Prepare socker timeout
  struct timeval tv;
  tv.tv_sec = 4;
  tv.tv_usec = 0;
  setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

  // Allow address reuse so we can rebind to the same port,
  // after restarting the server.
  if (setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &(int){1}, sizeof(int)) <
      0) {
    perror("setsockopt");
    exit(EXIT_FAILURE);
  }

  struct sockaddr_in srv_addr = {
      .sin_family = AF_INET,
      .sin_addr.s_addr = htonl(INADDR_ANY),
      .sin_port = htons(port),
  };
  if (bind(sockfd, (struct sockaddr *)&srv_addr, sizeof(srv_addr))) {
    perror("bind");
    exit(EXIT_FAILURE);
  }
  fprintf(stderr, "Receiving on port: %d\n", port);

  uint32_t seq_num = 0;
  ack_pkt_t ack_pkt;
  ssize_t len;
  ssize_t last_len = MAX_CHUNK_SIZE + offsetof(data_pkt_t, data);
  do { // Iterate over segments, until last the segment is detected.
    // Receive segment.
    struct sockaddr_in src_addr;
    data_pkt_t data_pkt;
    len =
        recvfrom(sockfd, &data_pkt, sizeof(data_pkt), 0,
                 (struct sockaddr *)&src_addr, &(socklen_t){sizeof(src_addr)});
    if (len == -1){
      if (last_len == MAX_CHUNK_SIZE + offsetof(data_pkt_t, data)){
        remove(file_name);
        exit(EXIT_FAILURE);
      }
      continue;
    } 
    printf("Received segment %d, size %ld.\n", ntohl(data_pkt.seq_num), len);
    last_len = len;

    // Prepare ackowledgement.
    ack_pkt.seq_num = htonl(seq_num++);

    // Send acknowledgement.
    ssize_t sent_len =
        sendto(sockfd, &ack_pkt, sizeof(ack_pkt), 0,
               (struct sockaddr *)&src_addr, sizeof(src_addr));
    printf("Sending acknowledgement %d, size %ld.\n", ntohl(ack_pkt.seq_num),
           sizeof(ack_pkt));
    if (sent_len != sizeof(ack_pkt)) {
      fprintf(stderr, "Truncated acknowledgement packet.\n");
      exit(EXIT_FAILURE);
    }

    // Write data to file.
    fwrite(data_pkt.data, 1, len - offsetof(data_pkt_t, data), file);
  } while (len != -1);//while (len == sizeof(data_pkt_t));

  // Clean up and exit.
  close(sockfd);
  fclose(file);

  return EXIT_SUCCESS;
}
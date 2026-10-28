#include "packet-format.h"
#include <limits.h>
#include <netdb.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

void sendsegment(struct sockaddr_in srv_addr, int sockfd, data_pkt_t data_pkt, int data_len){
  ssize_t sent_len =
      sendto(sockfd, &data_pkt, offsetof(data_pkt_t, data) + data_len, 0,
              (struct sockaddr *)&srv_addr, sizeof(srv_addr));
  printf("Sending segment %d, size %ld.\n", ntohl(data_pkt.seq_num),
          offsetof(data_pkt_t, data) + data_len);
  if (sent_len != offsetof(data_pkt_t, data) + data_len) {
    fprintf(stderr, "Truncated packet.\n");
    exit(EXIT_FAILURE);
  }  
  sleep(1);
}

uint32_t receiveack(int sockfd){
  struct sockaddr_in src_addr;
  ack_pkt_t ack_pkt;
  ssize_t ack_len =
      recvfrom(sockfd, &ack_pkt, sizeof(ack_pkt), 0,
                (struct sockaddr *)&src_addr, &(socklen_t){sizeof(src_addr)});
  if (ack_len != -1)
  printf("Received acknowledgement seq_num %d, size %ld.\n", ntohl(ack_pkt.seq_num), ack_len);
  else return -1;
  return ntohl(ack_pkt.seq_num);
}

void sendfile(FILE *file, struct sockaddr_in srv_addr, int sockfd, int window_size){
  uint32_t seq_num = 0;
  data_pkt_t data_pkt;
  size_t data_len;
  uint32_t last_ack = 0;
  //ssize_t ack_len;
  do { // Generate segments from file, until the the end of the file.
    while(seq_num < last_ack + window_size){
    // Prepare data segment.
    data_pkt.seq_num = htonl(seq_num++);

    // Load data from file.
    data_len = fread(data_pkt.data, 1, sizeof(data_pkt.data), file);

    // Send segment.
      sendsegment(srv_addr, sockfd, data_pkt, data_len);
    }
    // Receive acknowledgement.
    last_ack = receiveack(sockfd);
  } while (!(feof(file) && data_len < sizeof(data_pkt.data)));
  while(last_ack != -1){
    last_ack = receiveack(sockfd);
  }

}

int main(int argc, char *argv[]) {
  char *file_name = argv[1];
  char *host = argv[2];
  int port = atoi(argv[3]);
  int window_size = atoi(argv[4]);

  FILE *file = fopen(file_name, "r");
  if (!file) {
    perror("fopen");
    exit(EXIT_FAILURE);
  }

  // Prepare server host address.
  struct hostent *he;
  if (!(he = gethostbyname(host))) {
    perror("gethostbyname");
    exit(EXIT_FAILURE);
  }

  struct sockaddr_in srv_addr = {
      .sin_family = AF_INET,
      .sin_port = htons(port),
      .sin_addr = *((struct in_addr *)he->h_addr),
  };

  int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
  if (sockfd == -1) {
    perror("socket");
    exit(EXIT_FAILURE);
  }

  // Prepare socker timeout
  struct timeval tv;
  tv.tv_sec = 1;
  tv.tv_usec = 0;
  setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

  sendfile(file, srv_addr, sockfd, window_size);

  // Clean up and exit.
  close(sockfd);
  fclose(file);

  return EXIT_SUCCESS;
}
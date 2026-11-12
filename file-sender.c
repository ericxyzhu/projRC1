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
  printf("Sender: Sending segment %d, size %ld.\n", ntohl(data_pkt.seq_num),
          offsetof(data_pkt_t, data) + data_len);
  if (sent_len != offsetof(data_pkt_t, data) + data_len) {
    fprintf(stderr, "Truncated packet.\n");
    exit(EXIT_FAILURE);
  }  
  //sleep(1);
}

ack_pkt_t receiveack(int sockfd){
  struct sockaddr_in src_addr;
  ack_pkt_t ack_pkt;
  ssize_t ack_len =
      recvfrom(sockfd, &ack_pkt, sizeof(ack_pkt), 0,
                (struct sockaddr *)&src_addr, &(socklen_t){sizeof(src_addr)});
  if (ack_len == -1){
    ack_pkt.seq_num = ntohl(0);
    ack_pkt.selective_acks = ntohl(0);
  }
  //if (ack_len != -1)
  printf("Sender: Received acknowledgement seq_num %d, size %ld, sel_acks %d.\n", ntohl(ack_pkt.seq_num), ack_len, ntohl(ack_pkt.selective_acks));
  return ack_pkt;
}

void sendfile(FILE *file, struct sockaddr_in srv_addr, int sockfd, int window_size){
  uint32_t seq_num = 0;
  data_pkt_t data_pkt;
  size_t data_len;
  uint32_t last_ack = -1;
  uint32_t base = 0;
  uint32_t dup_ack_cnt = 0;
  uint32_t selective_acks = 0;
  ack_pkt_t ack;
  int should_skip = 0;

  // Find file size.
  fseek(file, 0, SEEK_END);
  long file_size = ftell(file);

  do { // Generate segments from file, until the the end of the file.
    while(seq_num < base + window_size){
      //printf("seq_num: %d\n", seq_num);
      //printf("base: %d\n", base);

      //printf("selective_acks: %d\n", selective_acks);

      // Move file pointer to correct place.
      fseek(file, seq_num * sizeof(data_pkt.data), SEEK_SET);

      //if (feof(file)) break;
      // Check if the file pointer is already beyond EOF.
      if (ftell(file) > file_size) break;

      // Prepare data segment.
      data_pkt.seq_num = htonl(seq_num++);

      // Load data from file.
      data_len = fread(data_pkt.data, 1, sizeof(data_pkt.data), file);

      // Send segment.
      sendsegment(srv_addr, sockfd, data_pkt, data_len);

      should_skip = 0;
      //if (data_len < sizeof(data_pkt.data)) break;

      // Check if the packet was received before.
      /*if (selective_acks % 2 == 1){
        should_skip = 1;
      }
      selective_acks = selective_acks >> 1;
      if (should_skip){
        seq_num++;
        base++;
        continue;
      }*/

      while (selective_acks % 2 == 1){
        seq_num++;
        base++;
        selective_acks = selective_acks >> 1;
        should_skip = 1;
      }
      //printf("%d\n", selective_acks);
      if (should_skip) break;
    }
    // Receive acknowledgement.
    ack = receiveack(sockfd);
    //printf("ack.seq_num: %d\n", ntohl(ack.seq_num));
    //printf("seq_num: %d\n", seq_num);

    // When to stop transmission.
    //if (data_len < sizeof(data_pkt.data) && ntohl(ack.seq_num) >= seq_num && ntohl(ack.seq_num) != 0) break;
    fseek(file, ntohl(ack.seq_num) * sizeof(data_pkt.data), SEEK_SET);
    if (ftell(file) > file_size) break;

    if (ntohl(ack.selective_acks) != 0) selective_acks = ntohl(ack.selective_acks);

    // Detect duplicate acknowledgements.
    if (ntohl(ack.seq_num) == last_ack){
      dup_ack_cnt++;
      data_len = sizeof(data_pkt.data);
    } else {
      dup_ack_cnt = 0;
    }

    // Advance sending window.
    //printf("%d %d\n", ntohl(ack.seq_num), base);
    if (ntohl(ack.seq_num) >= base + 1){
      base++;
    }

    // Fast retransmission after 3 duplicate acknowledgements.
    //printf("dup_ack_cnt: %d\n", dup_ack_cnt);
    if (dup_ack_cnt == 3){
      printf("Sender: Triple duplicate acknowledgements\n");
      seq_num = ntohl(ack.seq_num);
      dup_ack_cnt = 0;
      //data_len = sizeof(data_pkt.data);
      continue;
    }

    // Timeout handling.
    if (ntohl(ack.seq_num) == 0){
      printf("Sender: Timeout - No acknowledgement received\n");
      if (last_ack > 0) seq_num = last_ack;
      else seq_num = base;
      //data_len = sizeof(data_pkt.data); // To avoid the loop ending when EOF.
      continue;
    }

    last_ack = ntohl(ack.seq_num);
    //printf("last_ack: %d\n", last_ack);
    //printf("seq_num: %d\n", seq_num);
    //printf("%d %d\n", !(feof(file) && data_len < sizeof(data_pkt.data)), last_ack < seq_num + window_size);
  } while (1);//(!(feof(file) && data_len < sizeof(data_pkt.data)));
  printf("Sender: Transmission ended\n");
  /*while(last_ack != 0){
    ack = receiveack(sockfd);
    last_ack = ntohl(ack.seq_num);
  }*/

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
  printf("Sender: ending\n");

  return EXIT_SUCCESS;
}
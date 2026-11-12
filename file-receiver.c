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

void receive_file(FILE *file, int sockfd, char *file_name, int window_size){
    uint32_t seq_num = 1;
    ack_pkt_t ack_pkt;
    ssize_t len;
    //ssize_t last_len = MAX_CHUNK_SIZE + offsetof(data_pkt_t, data);
    ssize_t recv_base = 0;
    uint32_t selective_acks = 0;
    ssize_t write_offset;
    int received_ending_pkt = 0;
    //uint32_t ending_seq_num = 0;
    do { // Iterate over segments, until last the segment is detected.
      // Receive segment.
      //printf("recv_base: %ld\n", recv_base);
      //printf("seq_num: %d\n", seq_num);
      struct sockaddr_in src_addr;
      data_pkt_t data_pkt;
      
      len =
          recvfrom(sockfd, &data_pkt, sizeof(data_pkt), 0,
                  (struct sockaddr *)&src_addr, &(socklen_t){sizeof(src_addr)});
      if (len == -1){
        if (!received_ending_pkt){
          remove(file_name);
          exit(EXIT_FAILURE);
        }
        break;
      } 
      printf("Receiver: Received segment %d, size %ld.\n", ntohl(data_pkt.seq_num), len);
      seq_num = ntohl(data_pkt.seq_num);
      write_offset = seq_num;

      // Check if this is the ending packet of the file
      if (seq_num < recv_base + window_size){
        if (len >= 0 && len < sizeof(data_pkt)){
          received_ending_pkt = 1;
          //ending_seq_num = seq_num;
        } 
      }

      // Check if the packet is in correct order.
      //if (seq_num < recv_base/* || seq_num >= recv_base + window_size*/) continue;
      if (seq_num == recv_base){
        recv_base++;
        //if (selective_acks != 0) selective_acks = selective_acks >> 1;
        while (selective_acks % 2 == 1){
          recv_base++;
          if (selective_acks != 0) selective_acks = selective_acks >> 1;
        }
        if (seq_num < recv_base -1) seq_num = recv_base - 1;
        //printf("sel_ack: %d\n", selective_acks);
      } else {
        // Check if the packet is in the valid window.
        if (seq_num > recv_base && seq_num < recv_base + window_size){
          int pos = seq_num - recv_base - 1;
          selective_acks = selective_acks | (1<<pos);
        } 
      }
      //last_len = len;
      
      // Move file pointer to correct place.
      fseek(file, write_offset * sizeof(data_pkt.data), SEEK_SET);
      
      // Write data to file.
      fwrite(data_pkt.data, 1, len - offsetof(data_pkt_t, data), file);
      
      // Prepare ackowledgement.
      ack_pkt.seq_num = htonl(recv_base);
      ack_pkt.selective_acks = htonl(selective_acks);
      
      // Send acknowledgement.
      ssize_t sent_len =
          sendto(sockfd, &ack_pkt, sizeof(ack_pkt), 0,
                (struct sockaddr *)&src_addr, sizeof(src_addr));
      printf("Receiver: Sending acknowledgement seq_num %d, sel_ack %d.\n", ntohl(ack_pkt.seq_num), ntohl(ack_pkt.selective_acks));
      if (sent_len != sizeof(ack_pkt)) {
        fprintf(stderr, "Truncated acknowledgement packet.\n");
        exit(EXIT_FAILURE);
      }
      //printf("recv_seq_num: %d\n", seq_num);
      //printf("recv_base: %ld\n", recv_base);
      //printf("received_ending_pkt: %d\n", received_ending_pkt);
    } while (1);//(!(received_ending_pkt == 1 && recv_base > ending_seq_num));//(len == sizeof(data_pkt_t) || recv_base < seq_num + 1 || received_ending_pkt == 0);
}

int main(int argc, char *argv[]) {
  char *file_name = argv[1];
  int port = atoi(argv[2]);
  int window_size = atoi(argv[3]);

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

  receive_file(file, sockfd, file_name, window_size);

  // Clean up and exit.
  close(sockfd);
  fclose(file);
  printf("Receiver: ending.\n");

  return EXIT_SUCCESS;
}
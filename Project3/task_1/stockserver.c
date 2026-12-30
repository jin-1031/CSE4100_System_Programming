#include "csapp.h"
#include <semaphore.h>
#include <signal.h>   // 시그널 처리
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define MAXLINE 8192
static int quiet;

// 이진 탐색 트리에 저장할 주식 정보 노드
typedef struct StockNode {
    int stock_id;           // 주식 고유 ID
    int available_shares;   // 남은 주식 수량
    int fixed_price;        // 주식 단가는 변하지 않음

    // Readers-Writer 락용 세마포어와 카운터
    int reader_count;       // 이 노드를 읽고 있는 스레드 수
    sem_t read_mutex;       // reader_count 보호용
    sem_t write_mutex;      // 쓰기 작업 단독 접근용

    struct StockNode* left;   // 왼쪽 자식 (ID 작을 때)
    struct StockNode* right;  // 오른쪽 자식 (ID 클 때)
} StockNode;

// 트리의 루트 노드 포인터
static StockNode* stock_root = NULL;

// select()에서 사용할 최대 파일 디스크립터와 fd_set
static int max_fd = -1;
static fd_set all_fds;
static int server_listen_fd;

// 클라이언트별 Rio 상태 저장
static rio_t rio_buffers[FD_SETSIZE];

// 클라이언트별 IP/포트 문자열 (로그 출력용)
static char client_ip[FD_SETSIZE][MAXLINE];
static char client_port_str[FD_SETSIZE][MAXLINE];

// 현재 활성화된 클라이언트 수
static int active_clients = 0;

// SIGINT(Ctrl+C) 받았는지 표시하는 플래그
static volatile sig_atomic_t shutdown_requested = 0;

// SIGINT 핸들러
void handle_sigint(int sig);
void setup_signal_handler(void);

// 주식 정보 파일 입출력
void load_stocks_from_file(const char* filename);
void save_stocks_to_file(const char* filename);

// 트리 노드 생성/삽입/검색/해제
StockNode* create_stock_node(int id, int shares, int price);
StockNode* add_stock_node(StockNode* node, int id, int shares, int price);
StockNode* search_stock_node(StockNode* node, int id);
void free_stock_tree(StockNode* node);

// “읽기” 블록 처리: 노드 데이터 읽기용
void fetch_node_line(StockNode* node, char* buffer, int* offset);

// “쓰기” 블록 처리: ID 기반 재고 변경
// is_buy = 1 → 구매, is_buy = 0 → 판매
// 반환값: 1 = 성공, 0 = 실패
int modify_stock(int id, int amount, int is_buy, char* response);

// 클라이언트 연결 종료 및 정리
void disconnect_client(int connfd);

// 클라이언트 요청 처리
void process_client_command(int connfd);

void handle_sigint(int sig) {
    shutdown_requested = 1;
    // Ctrl+C 시점에 즉시 저장
    save_stocks_to_file("stock.txt");
    exit(0);
}

// SIGINT가 발생했을 때 handle_sigint을 호출하도록 등록
void setup_signal_handler(void) {
    struct sigaction sa;
    sa.sa_handler = handle_sigint;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    if (sigaction(SIGINT, &sa, NULL) < 0) {
        unix_error("sigaction error");
    }
}

// stock.txt에서 "ID 남은수량 가격" 형식으로 읽어 트리에 삽입
void load_stocks_from_file(const char* filename) {
    FILE* fp = fopen(filename, "r");
    if (fp == NULL) {
        fprintf(stderr, "Error: '%s' 파일을 열 수 없습니다.\n", filename);
        exit(1);
    }
    int id, shares, price;
    while (fscanf(fp, "%d %d %d\n", &id, &shares, &price) == 3) {
        stock_root = add_stock_node(stock_root, id, shares, price);
    }
    fclose(fp);
}

// 트리를 중위 순회하여 버퍼에 “ID 남은수량 가격\n”을 쌓고 파일에 한 번에 기록
void save_stocks_to_file(const char* filename) {
    FILE* fp = fopen(filename, "w");
    if (fp == NULL) {
        fprintf(stderr, "Error: '%s' 파일에 쓸 수 없습니다.\n", filename);
        return;
    }

    // 큰 버퍼 할당
    char* output_buffer = Malloc(1024 * 1024);
    int offset = 0;

    // 재귀 중위 순회를 위한 함수 포인터
    void (*inorder_rec)(StockNode*, char*, int*);
    void inorder_rec_impl(StockNode * node, char* buf, int* off) {
        if (!node) return;
        inorder_rec(node->left, buf, off);  // 왼쪽 서브트리 순회
        fetch_node_line(node, buf, off); // 현재 노드 정보 읽기
        inorder_rec(node->right, buf, off);
    }
    inorder_rec = inorder_rec_impl; 

    inorder_rec(stock_root, output_buffer, &offset); // 루트부터 중위 순회 시작

    // 버퍼에 누적된 내용을 한 번에 파일에 씀
    fwrite(output_buffer, 1, offset, fp);
    fflush(fp);
    fsync(fileno(fp));
    Free(output_buffer);
    fclose(fp);
}

// 새 StockNode를 메모리 할당하고 초기화해서 반환
StockNode* create_stock_node(int id, int shares, int price) {
    StockNode* new_node = Malloc(sizeof(StockNode));
    new_node->stock_id = id;
    new_node->available_shares = shares;
    new_node->fixed_price = price;
    new_node->reader_count = 0;
    sem_init(&new_node->read_mutex, 0, 1);
    sem_init(&new_node->write_mutex, 0, 1);
    new_node->left = new_node->right = NULL;
    return new_node;
}

// ID 기준으로 재귀 삽입 (없으면 새 노드 생성)
StockNode* add_stock_node(StockNode* node, int id, int shares, int price) {
    if (node == NULL) {
        return create_stock_node(id, shares, price);
    }
    if (id < node->stock_id) {
        node->left = add_stock_node(node->left, id, shares, price);
    }
    else {
        node->right = add_stock_node(node->right, id, shares, price);
    }
    return node;
}

// ID 검색: 재귀적으로 탐색하여 해당 노드를 반환, 없으면 NULL
StockNode* search_stock_node(StockNode* node, int id) {
    if (node == NULL) return NULL;
    if (id == node->stock_id) return node;
    if (id < node->stock_id) return search_stock_node(node->left, id);
    else return search_stock_node(node->right, id);
}

// 트리에 할당된 메모리 모두 해제
void free_stock_tree(StockNode* node) {
    if (node == NULL) return;
    free_stock_tree(node->left);
    free_stock_tree(node->right);
    sem_destroy(&node->read_mutex);
    sem_destroy(&node->write_mutex);
    Free(node);
}

// 노드 정보를 읽어 "ID 남은수량 가격\n" 형태로 buffer에 붙임
// 내부적으로 락/언락을 처리
void fetch_node_line(StockNode* node, char* buffer, int* offset) {
    // 읽기 락: 첫 번째 reader는 쓰기 차단
    P(&node->read_mutex);
    node->reader_count++;
    if (node->reader_count == 1) {
        P(&node->write_mutex);
    }
    V(&node->read_mutex);

    // 공유 데이터 읽기
    *offset += sprintf(buffer + *offset, "%d %d %d\n", node->stock_id, node->available_shares, node->fixed_price);

    // 읽기 락 해제: 마지막 reader면 쓰기 허용
    P(&node->read_mutex);
    node->reader_count--;
    if (node->reader_count == 0) {
        V(&node->write_mutex);
    }
    V(&node->read_mutex);
}

// ID 기반 재고 변경: 구매 혹은 판매 처리
// is_buy=1이면 구매, 부족하면 실패(0) 반환. is_buy=0이면 판매, 항상 성공.
// response에는 클라이언트에 보낼 메시지를 복사해 둠.
int modify_stock(int id, int amount, int is_buy, char* response) {
    StockNode* target = search_stock_node(stock_root, id);

    if (is_buy) {
        if (target == NULL) {
            // 노드가 없으면 실패
            strcpy(response, "Not enough left stocks\n");
            return 0;
        }
        // 쓰기 락: 재고 확인 후 업데이트
        P(&target->write_mutex);
        if (target->available_shares < amount) {
            sprintf(response, "Not enough left stocks\n");
            V(&target->write_mutex); // 락 해제
            return 0;
        }
        target->available_shares -= amount;
        sprintf(response, "[buy] success\n");
        V(&target->write_mutex);
        return 1;
    }
    else {
        // 판매: 노드가 없으면 노드를 만들지 않고도 성공 메시지 반환
        if (target == NULL) {
            strcpy(response, "[sell] success\n");
            return 1;
        }
        P(&target->write_mutex); // 쓰기 락
        target->available_shares += amount;
        strcpy(response, "[sell] success\n");
        V(&target->write_mutex);
        return 1;
    }
}

// 클라이언트 연결 종료 시 로그, 카운트 감소, fd_set 정리, 필요 시 파일 저장
void disconnect_client(int connfd) {
    active_clients--;
    // printf("Disconnected from (%s, %s)\n", client_ip[connfd], client_port_str[connfd]);
    Close(connfd);
    FD_CLR(connfd, &all_fds); // select() 대상에서 제거
    // 마지막 클라이언트가 떠나면 저장 (SIGINT 중이 아닐 때)
    if (active_clients == 0 && !shutdown_requested) {
        save_stocks_to_file("stock.txt");
    }
}

// 단일 요청(한 줄)만 처리하는 함수: show, buy, sell, exit
void process_client_command(int connfd) {
    char request_buffer[MAXLINE];
    rio_t* rio_ptr = &rio_buffers[connfd];

    ssize_t n = Rio_readlineb(rio_ptr, request_buffer, MAXLINE);
    if (n <= 0) {
        // 연결이 끊겼거나 읽을 데이터 없음
        disconnect_client(connfd);
        return;
    }

    if (!quiet) printf("server received %zd bytes\n", n);
    request_buffer[strcspn(request_buffer, "\r\n")] = '\0';
    if (request_buffer[0] == '\0') return;

    char* saveptr;
    char* cmd = strtok_r(request_buffer, " ", &saveptr);
    char response_buffer[MAXLINE];
    memset(response_buffer, 0, MAXLINE);

    if (strcmp(cmd, "show") == 0) {
        // show: 트리를 중위 순회하며 모든 노드의 정보를 buffer에 작성
        char* temp_buf = Malloc(1024 * 1024);
        int offset = 0;

        // 재귀 중위 순회
        void (*inorder_rec)(StockNode*, char*, int*);
        void inorder_rec_impl(StockNode * node, char* buf, int* off) {
            if (!node) return;
            inorder_rec(node->left, buf, off);
            fetch_node_line(node, buf, off);
            inorder_rec(node->right, buf, off);
        }
        inorder_rec = inorder_rec_impl;
        inorder_rec(stock_root, temp_buf, &offset);

        memcpy(response_buffer, temp_buf, offset);
        Rio_writen(connfd, response_buffer, MAXLINE);
        Free(temp_buf);

        // printf("-> [DEBUG] show 명령 처리 완료\n");

    }
    else if (strcmp(cmd, "buy") == 0) {
        // buy [ID] [수량]
        char* id_str = strtok_r(NULL, " ", &saveptr);
        char* amt_str = strtok_r(NULL, " ", &saveptr);
        int id = atoi(id_str);
        int amount = atoi(amt_str);

        //printf("[로그] BUY 요청: ID=%d, 요청수=%d\n", id, amount);
        int success = modify_stock(id, amount, 1, response_buffer);
        Rio_writen(connfd, response_buffer, MAXLINE);
        if (success) {
            //printf("[로그] BUY 성공: ID=%d, 구매수=%d\n", id, amount);
        }
        else {
            //printf("[로그] BUY 실패: ID=%d, 요청수=%d\n", id, amount);
        }
        // printf("-> [DEBUG] buy 명령 처리 완료\n");
        // 지금 파일 저장은 하지 않음

    }
    else if (strcmp(cmd, "sell") == 0) {
        // sell [ID] [수량]
        char* id_str = strtok_r(NULL, " ", &saveptr);
        char* amt_str = strtok_r(NULL, " ", &saveptr);
        int id = atoi(id_str);
        int amount = atoi(amt_str);

        //printf("[로그] SELL 요청: ID=%d, 수량=%d\n", id, amount);
        modify_stock(id, amount, 0, response_buffer);
        Rio_writen(connfd, response_buffer, MAXLINE);
        //printf("[로그] SELL 처리 완료: ID=%d, 수량=%d\n", id, amount);
        // printf("-> [DEBUG] sell 명령 처리 완료\n");
        // 지금 파일 저장은 하지 않음

    }
    else if (strcmp(cmd, "exit") == 0) {
        disconnect_client(connfd);
        // printf("-> [DEBUG] exit 명령 처리 완료\n");
    }
    // 그 외 명령은 무시
}

int main(int argc, char** argv) {
    quiet = getenv("STOCK_QUIET") != NULL;
    int connfd, sockfd, nready;
    struct sockaddr_storage client_addr;
    socklen_t client_len;
    char hostname[MAXLINE], port[MAXLINE];

    if (argc != 2) {
        fprintf(stderr, "Usage: %s <port>\n", argv[0]);
        exit(1);
    }

    setup_signal_handler(); // SIGINT(Ctrl+C) 처리
    load_stocks_from_file("stock.txt"); // 서버 시작 전에 stock.txt 파일을 트리로 로드

    server_listen_fd = Open_listenfd(argv[1]);
    max_fd = server_listen_fd; 

    // 모든 FD 집합 초기화, 서버를 집합에 추가
    FD_ZERO(&all_fds);
    FD_SET(server_listen_fd, &all_fds);

    //printf("서버 시작: 포트 %s에서 대기 중...\n", argv[1]);

    while (!shutdown_requested) {
        fd_set read_set = all_fds;
        nready = Select(max_fd + 1, &read_set, NULL, NULL, NULL);

        // 서버에서 새 연결 요청이 있는지 확인
        if (FD_ISSET(server_listen_fd, &read_set)) {
            client_len = sizeof(client_addr);
            connfd = Accept(server_listen_fd, (SA*)&client_addr, &client_len);
            // 클라이언트 주소 정보를 hostname, port 문자열로 변환
            Getnameinfo((SA*)&client_addr, client_len, hostname, MAXLINE, port, MAXLINE, 0);

            strcpy(client_ip[connfd], hostname);
            strcpy(client_port_str[connfd], port);
            active_clients++;
            printf("Connected to (%s, %s)\n", hostname, port);

            Rio_readinitb(&rio_buffers[connfd], connfd);  // Rio용 버퍼 초기화 및 FD 집합에 추가
            FD_SET(connfd, &all_fds);
            if (connfd > max_fd) max_fd = connfd;

            if (--nready <= 0) continue; // 새로운 연결만 처리했으면 루프 반복
        }
        // 클라이언트의 요청이 있는지 확인
        for (sockfd = server_listen_fd + 1; sockfd <= max_fd; sockfd++) {
            if (FD_ISSET(sockfd, &read_set)) {
                process_client_command(sockfd);
                if (--nready <= 0) break;
            }
        }
    }

    // SIGINT 처리
    //printf("\nSIGINT 감지! 'stock.txt'에 저장 후 서버 종료합니다...\n");
    for (int fd = server_listen_fd + 1; fd <= max_fd; fd++) {
        if (FD_ISSET(fd, &all_fds)) {
            // printf("클라이언트 연결 강제 종료: (%s, %s)\n", client_ip[fd], client_port_str[fd]);
            Close(fd);
        }
    }
    Close(server_listen_fd);

    save_stocks_to_file("stock.txt"); // 트리 정보를 텍스트 파일에 저장
    free_stock_tree(stock_root);

    // printf("서버가 정상 종료되었습니다.\n");
    return 0;
}

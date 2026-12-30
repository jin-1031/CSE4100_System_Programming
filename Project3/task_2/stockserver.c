#include "csapp.h"
#include <semaphore.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define MAXLINE       8192   // 최대 메시지 크기
static int quiet;
#define QUEUE_SIZE    500    // 큐(중간 버퍼) 크기
#define WORKER_COUNT  50     // 워커 스레드 개수
#define MAX_CONN_FD   FD_SETSIZE  // 클라이언트 수 제한

// 주식 정보 저장용 이진 탐색 트리 노드 구조체
typedef struct StockNode {
    int stock_id;           // 주식 ID
    int remaining;          // 남은 주식 수량
    int fixed_price;        // 고정된 주식 가격

    // Readers-Writers 락
    int reader_cnt;         // 현재 읽기 중인 스레드 수
    sem_t read_lock;        // reader_cnt 보호용
    sem_t write_lock;       // 쓰기 전용 락

    struct StockNode *left, *right;
} StockNode;

// 트리의 루트
static StockNode *stock_tree = NULL;

typedef struct {
    int buf[QUEUE_SIZE];  // FD 저장 버퍼
    int front, rear; // 순환 버퍼 인덱스
    sem_t mutex;     // 버퍼 접근 보호
    sem_t slots;     // 빈 슬롯 수
    sem_t items;     // 채워진 슬롯 수
} conn_queue_t;

static conn_queue_t conn_queue;

// 클라이언트별 IP/Port 저장 (로그 출력용)
static char client_ip[MAX_CONN_FD][MAXLINE];
static char client_port[MAX_CONN_FD][MAXLINE];
static int active_clients = 0; // 현재 활성 클라이언트 수
static pthread_mutex_t client_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile sig_atomic_t sigint_flag = 0;
static int listen_fd;

// 시그널 처리
void on_sigint(int sig);
void setup_sigint(void);

// 파일 입출력 및 트리 조작
void load_stock_data(const char *filename);
void save_stock_data(const char *filename);
StockNode *add_stock_node(StockNode *node, int id, int qty, int price);
StockNode *get_stock_node(StockNode *node, int id);
void destroy_stock_tree(StockNode *node);

// 트리 출력 (읽기 락 통합)
void collect_stock_info(StockNode *node, char *buf, int *pos);

// 재고 변경 (구매/판매)
int perform_trade(int id, int qty, int is_buy, char *resp_buf);

// 클라이언트 연결 종료 처리
void close_client(int connfd);

// 클라이언트 요청 처리 (Worker 스레드에서 호출)
void process_client(int connfd);

// 큐 함수
void init_queue(conn_queue_t *q);
void enqueue(conn_queue_t *q, int fd);
int dequeue(conn_queue_t *q);

// SIGINT 핸들러: Ctrl+C 시 호출
void on_sigint(int sig) {
    sigint_flag = 1;
    Close(listen_fd);               // accept() 블록 해제
    save_stock_data("stock.txt");   // 즉시 파일 저장
    exit(0);
}

// SIGINT 시그널 등록
void setup_sigint(void) {
    struct sigaction act;
    act.sa_handler = on_sigint;
    sigemptyset(&act.sa_mask);
    act.sa_flags = 0;
    if (sigaction(SIGINT, &act, NULL) < 0) {
        unix_error("sigaction error");
    }
}

// stock.txt 파일에서 "ID 수량 가격" 형식으로 읽어 BST에 삽입
void load_stock_data(const char *filename) {
    FILE *fp = fopen(filename, "r");
    if (!fp) {
        fprintf(stderr, "Error: '%s' 파일 열기 실패\n", filename);
        exit(1);
    }
    int id, qty, price;
    while (fscanf(fp, "%d %d %d\n", &id, &qty, &price) == 3) {
        stock_tree = add_stock_node(stock_tree, id, qty, price);
    }
    fclose(fp);
}

// BST를 중위 순회하며 버퍼에 정보 누적 후 파일에 저장
void save_stock_data(const char *filename) {
    FILE *fp = fopen(filename, "w");
    if (!fp) {
        fprintf(stderr, "Error: '%s' 파일 쓰기 실패\n", filename);
        return;
    }
    char *buf = Malloc(1024 * 1024);
    int pos = 0;
    collect_stock_info(stock_tree, buf, &pos); // 중위 순회하며 버퍼 채움
    fwrite(buf, 1, pos, fp);
    fflush(fp);
    fsync(fileno(fp));
    Free(buf);
    fclose(fp);
}

// BST에 새로운 노드를 삽입하는 재귀 함수 (ID 기준)
StockNode *add_stock_node(StockNode *node, int id, int qty, int price) {
    if (!node) {
        StockNode *n = Malloc(sizeof(StockNode));
        n->stock_id = id;
        n->remaining = qty;
        n->fixed_price = price;
        n->reader_cnt = 0;
        sem_init(&n->read_lock, 0, 1);
        sem_init(&n->write_lock, 0, 1);
        n->left = n->right = NULL;
        // printf("[Debug] 노드 생성: ID=%d, 수량=%d, 가격=%d\n", id, qty, price);
        return n;
    }
    if (id < node->stock_id) {
        node->left = add_stock_node(node->left, id, qty, price);
    } else {
        node->right = add_stock_node(node->right, id, qty, price);
    }
    return node;
}

// BST에서 ID로 노드 탐색
StockNode *get_stock_node(StockNode *node, int id) {
    while (node) {
        if (id == node->stock_id) return node;
        node = (id < node->stock_id) ? node->left : node->right;
    }
    return NULL;
}

// BST 전체 메모리 해제
void destroy_stock_tree(StockNode *node) {
    if (!node) return;
    destroy_stock_tree(node->left);
    destroy_stock_tree(node->right);
    sem_destroy(&node->read_lock);
    sem_destroy(&node->write_lock);
    Free(node);
}

// BST 중위 순회하여 buf에 "ID 수량 가격\n" 추가
void collect_stock_info(StockNode *node, char *buf, int *pos) {
    if (!node) return;
    collect_stock_info(node->left, buf, pos);

    // 읽기 락: reader_cnt 관리 후 정보 추가
    P(&node->read_lock);
    node->reader_cnt++;
    if (node->reader_cnt == 1) P(&node->write_lock);
    V(&node->read_lock);

    // 노드 정보
    *pos += sprintf(buf + *pos, "%d %d %d\n", node->stock_id, node->remaining, node->fixed_price);

    P(&node->read_lock);
    node->reader_cnt--;
    if (node->reader_cnt == 0) V(&node->write_lock);
    V(&node->read_lock);

    collect_stock_info(node->right, buf, pos);
}

// 구매(is_buy=1) 또는 판매(is_buy=0) 처리
int perform_trade(int id, int qty, int is_buy, char *resp_buf) {
    StockNode *target = get_stock_node(stock_tree, id);
    if (is_buy) {
        if (!target) {
            strcpy(resp_buf, "Not enough left stocks\n");
            return 0;
        }
        P(&target->write_lock);
        if (target->remaining < qty) {
            sprintf(resp_buf, "Not enough left stocks\n");
            V(&target->write_lock);
            //printf("[Log] BUY 실패: ID=%d, 요청=%d, 남음=%d\n", id, qty, target->remaining);
            return 0;
        }
        target->remaining -= qty;
        sprintf(resp_buf, "[buy] success\n");
        V(&target->write_lock);
        //printf("[Log] BUY 성공: ID=%d, 구매=%d, 남음=%d\n", id, qty, target->remaining);
        return 1;
    } else {
        // 판매: 노드가 없으면 새로 만들지 않고도 성공 처리
        if (!target) {
            strcpy(resp_buf, "[sell] success\n");
            //printf("[Log] SELL: ID=%d (새 노드 없음), 수량=%d\n", id, qty);
            return 1;
        }
        P(&target->write_lock);
        target->remaining += qty;
        strcpy(resp_buf, "[sell] success\n");
        V(&target->write_lock);
        //printf("[Log] SELL 성공: ID=%d, 수량 추가=%d, 남음=%d\n", id, qty, target->remaining);
        return 1;
    }
}

// 클라이언트 연결 종료 시 호출
void close_client(int connfd) {
    pthread_mutex_lock(&client_lock);
    active_clients--;
    // printf("Disconnected from (%s, %s)\n", client_ip[connfd], client_port[connfd]);
    Close(connfd);
    if (active_clients == 0 && !sigint_flag) {
        save_stock_data("stock.txt");
    }
    pthread_mutex_unlock(&client_lock);
}

// 클라이언트 요청 처리 함수 (Worker 스레드에서 호출)
void process_client(int connfd) {
    rio_t rio;
    char recv_buf[MAXLINE], send_buf[MAXLINE];

    Rio_readinitb(&rio, connfd);
    while (1) {
        ssize_t n = Rio_readlineb(&rio, recv_buf, MAXLINE);
        if (n <= 0) break;

        if (!quiet) printf("server received %zd bytes\n", n);
        recv_buf[strcspn(recv_buf, "\r\n")] = '\0';
        if (recv_buf[0] == '\0') continue; // 빈 줄 무시

        char *sptr;
        char *cmd = strtok_r(recv_buf, " ", &sptr);
        memset(send_buf, 0, MAXLINE);

        if (strcmp(cmd, "show") == 0) { // show: 현재 트리 정보 전송
            char *temp = Malloc(1024 * 1024);
            int pos = 0;
            collect_stock_info(stock_tree, temp, &pos);
            memcpy(send_buf, temp, pos);
            Rio_writen(connfd, send_buf, MAXLINE);
            Free(temp);
            //printf("[Debug] show 처리 완료\n");

        } else if (strcmp(cmd, "buy") == 0) { // buy: perform_trade 호출 후 응답 전송
            char *id_s = strtok_r(NULL, " ", &sptr);
            char *qty_s = strtok_r(NULL, " ", &sptr);
            int id = atoi(id_s), qty = atoi(qty_s);
            //printf("[Debug] BUY 요청: ID=%d, 수량=%d\n", id, qty);
            perform_trade(id, qty, 1, send_buf);
            Rio_writen(connfd, send_buf, MAXLINE);
            //printf("[Debug] buy 완료\n");

        } else if (strcmp(cmd, "sell") == 0) { // sell: perform_trade 호출 후 응답 전송
            char *id_s = strtok_r(NULL, " ", &sptr);
            char *qty_s = strtok_r(NULL, " ", &sptr);
            int id = atoi(id_s), qty = atoi(qty_s);
            //printf("[Debug] SELL 요청: ID=%d, 수량=%d\n", id, qty);
            perform_trade(id, qty, 0, send_buf);
            Rio_writen(connfd, send_buf, MAXLINE);
            //printf("[Debug] sell 완료\n");

        } else if (strcmp(cmd, "exit") == 0) {
            break;
        }
        // 그 외 명령은 무시
    }
    close_client(connfd);
}

// 큐 초기화
void init_queue(conn_queue_t *q) {
    q->front = q->rear = 0;
    Sem_init(&q->mutex, 0, 1);
    Sem_init(&q->slots, 0, QUEUE_SIZE);
    Sem_init(&q->items, 0, 0);
}

// 큐에 FD 삽입 (Master 스레드에서 호출)
void enqueue(conn_queue_t *q, int fd) {
    P(&q->slots);
    P(&q->mutex);
    q->rear = (q->rear + 1) % QUEUE_SIZE;
    q->buf[q->rear] = fd;
    V(&q->mutex);
    V(&q->items);
}

// 큐에서 FD 꺼내기 (Worker 스레드에서 호출)
int dequeue(conn_queue_t *q) {
    int fd;
    P(&q->items);
    P(&q->mutex);
    q->front = (q->front + 1) % QUEUE_SIZE;
    fd = q->buf[q->front];
    V(&q->mutex);
    V(&q->slots);
    return fd;
}

// 워커 스레드
void *worker_thread(void *arg) {
    while (1) {
        int connfd = dequeue(&conn_queue);
        process_client(connfd);
    }
    return NULL;
}

int main(int argc, char **argv) {
    quiet = getenv("STOCK_QUIET") != NULL;
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <port>\n", argv[0]);
        exit(1);
    }

    setup_sigint();
    load_stock_data("stock.txt"); // stock.txt 파일 로드
    listen_fd = Open_listenfd(argv[1]);

    init_queue(&conn_queue);
    for (int i = 0; i < WORKER_COUNT; i++) {
        pthread_t tid;
        Pthread_create(&tid, NULL, worker_thread, NULL); // 워커 스레드 생성
    }

    // 클라이언트 연결 수락 후 큐에 삽입
    while (!sigint_flag) {
        struct sockaddr_storage client_addr;
        socklen_t client_len = sizeof(client_addr);
        int connfd = Accept(listen_fd, (SA *)&client_addr, &client_len);
        if (connfd < 0) {
            if (sigint_flag) break;
            else unix_error("Accept error");
        }
        Getnameinfo((SA *)&client_addr, client_len, client_ip[connfd], MAXLINE, client_port[connfd], MAXLINE, 0);
        pthread_mutex_lock(&client_lock);
        active_clients++;
        pthread_mutex_unlock(&client_lock);
        printf("Connected to (%s, %s)\n", client_ip[connfd], client_port[connfd]);
        enqueue(&conn_queue, connfd);
    }

    // SIGINT 시 이 아래는 실행되지 않음 (on_sigint에서 exit)
    save_stock_data("stock.txt");
    destroy_stock_tree(stock_tree);
    return 0;
}

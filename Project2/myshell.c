/* 프로토타입 추가: 시그널 핸들러, Pipe, Dup 함수 */
// 시그널 관련 핸들러 함수들의 프로토타입 선언 (SIGCHLD, SIGINT, SIGTSTP)
void sigchld_handler(int s);
void sigint_handler(int s);
void sigtstp_handler(int s);

// Pipe와 Dup의 래퍼 함수
int Pipe(int fd[2]);
int Dup(int fd);

/* $begin shellmain */
#include "csapp.h" // CSAPP 라이브러리 헤더: 다양한 에러 처리, 래퍼 함수 포함
#include <errno.h> // 에러 번호 사용 위한 라이브러리
#include <string.h> // 문자열 처리 함수 사용
#include <ctype.h>   // isspace 사용
#include <stdlib.h> // 표준 라이브러리 (exit, atoi 등)
#include <stdio.h> // 입출력 함수 사용

#define MAXARGS   128

/*** Added for job control ***/
// job 구조체: 백그라운드 작업 관리 위한 구조체 정의
#define MAXJOBS 1024
typedef struct job {
    int jid;              // 고유 job 번호
    pid_t pid;            // 프로세스 id
    char cmdline[MAXLINE]; // cmdline: 원본 명령어 저장, status: 1이면 Running, 0이면 Stopped
    int status;           // 1: Running, 0: Stopped
} job;
job jobs[MAXJOBS]; 
// jobs 배열은 slot별로 관리하며, 빈 slot은 pid==0으로 표시

/* 새로운 job 번호 생성: 현재 jobs 배열에서 pid가 0이 아닌 job들의 jid 최댓값 + 1 반환 
종료된 job은 slot에 pid와 jid 모두 0으로 초기화하여, 새로운 job 번호 계산 시 제외됨 */
int get_new_jid() {
    int max = 0;
    for (int i = 0; i < MAXJOBS; i++) {
        if (jobs[i].pid != 0 && jobs[i].jid > max)
            max = jobs[i].jid;
    }
    return max + 1;
}

/* 비교 함수: qsort()에서 사용, job들의 jid를 기준으로 오름차순 정렬 
(a, b)는 포인터에 대한 포인터임 (job*), 반환값은 두 job의 jid 차이 */
int cmp_jobs(const void *a, const void *b) {
    job *ja = *(job **)a;
    job *jb = *(job **)b;
    return ja->jid - jb->jid;
}

/* Function prototypes */
void eval(char *cmdline); // 명령어 평가 및 실행
void eval_pipe(char *cmdline); // 파이프가 포함된 명령어 처리
int parseline(char *buf, char **argv); // 입력된 문자열을 토큰화하여 argv 배열 채움
int builtin_command(char **argv); // 내장 명령어(cd, jobs, fg, bg, kill, exit/quit) 처리

// 전달된 문자열의 끝에 공백 제거 후 '&'가 없으면 " &"를 추가
void append_ampersand(char *cmd) {
    int len = strlen(cmd);
    while (len > 0 && isspace((unsigned char)cmd[len-1])) {
        cmd[len-1] = '\0';
        len--;
    }
    if (len == 0) return;
    if (cmd[len-1] != '&') {
        if (len + 3 < MAXLINE) { // 추가할 공간 확인 (" &" 2문자 + \0 이라 3)
            strcat(cmd, " &");
        }
    }
}

// 문자열 끝의 공백 제거 후 만약 '&'가 있으면 삭제하고, 후행 공백도 제거
void remove_ampersand(char *cmd) {
    int len = strlen(cmd);
    while (len > 0 && isspace((unsigned char)cmd[len-1])) {
        cmd[len-1] = '\0';
        len--;
    }
    if (len > 0 && cmd[len-1] == '&') {
        cmd[len-1] = '\0';
        while (len > 0 && isspace((unsigned char)cmd[len-1])) {
            cmd[len-1] = '\0';
            len--;
        }
    }
}

// job 검색: 전달된 job 번호(jid)를 이용하여 jobs 배열에서 해당 job을 찾음
job *find_job_by_jid(int jid) {
    for (int i = 0; i < MAXJOBS; i++) {
        if (jobs[i].pid != 0 && jobs[i].jid == jid)
            return &jobs[i];
    }
    return NULL;
}

//fg 프로세스 관리를 위해 사용
volatile pid_t fg_pid = 0;   // 현재 포그라운드 실행 중인 프로세스의 pid
volatile pid_t child_pid = 0;  // 최근 생성한 자식 프로세스의 pid

sigset_t mask, prev; // 시그널 차단용 mask 변수
char cmdline[MAXLINE]; // 사용자로부터 입력받은 명령 저장

// 빈 slot 검색: jobs 배열 중 pid가 0인 (빈) slot의 인덱스를 반환, 없으면 -1
int find_empty_job_slot() {
    for (int i = 0; i < MAXJOBS; i++) {
        if (jobs[i].pid == 0)
            return i;
    }
    return -1;
}

/* $begin main */
int main() 
{
    /* SIGNAL HANDLER 설정 */
    Signal(SIGCHLD, sigchld_handler); // 자식 프로세스 종료/정지 시 처리
    Signal(SIGINT, sigint_handler); // ctrl+c 처리(SIGINT)
    Signal(SIGTSTP, sigtstp_handler);  // ctrl+z 처리(SIGTSTP)
    Sigemptyset(&mask);
    Sigaddset(&mask, SIGCHLD);

    while (1) {
        // 명령 프롬프트 출력
        printf("CSE4100-SP-P2> ");
        fflush(stdout);
        // 한 줄 입력(stdin) - fgets()는 입력 후 개행 포함
        if (fgets(cmdline, MAXLINE, stdin) == NULL)   
            exit(0); 
        if (feof(stdin)) // EOF (예: Ctrl-D) 도달 시 종료
            exit(0);

        // 입력된 명령을 평가, 실행
        eval(cmdline); 
    } 
    return 0;
}
/* $end main */
  
/* $begin eval */
/* eval - Evaluate a command line 
입력된 명령에 파이프가 포함된 경우 eval_pipe()로 넘김*/
void eval(char *cmdline) {
    // 파이프 포함 여부 체크
    if (strchr(cmdline, '|') != NULL) {
         eval_pipe(cmdline);
         return;
    }

    char *argv[MAXARGS]; // execvp()에 사용할 인자 목록
    char buf[MAXLINE];   // 입력 명령 복사 후 수정할 버퍼
    int bg;              // 백그라운드 실행 여부(1이면 백그라운드)
    pid_t pid_local;     // 자식 프로세스 pid
    
    strcpy(buf, cmdline); // 입력 명령어를 buf에 복사
    bg = parseline(buf, argv); // 공백으로 토큰 분리, 처리
    if (argv[0] == NULL)
	    return;
    if (builtin_command(argv)) // 내장 명령어 처리시 리턴
        return;

    // 외부 명령어 실행: 자식 프로세스 fork 후 execvp로 실행
    if ((pid_local = Fork()) == 0) {
        if (execvp(argv[0], argv) < 0) {
            printf("%s: Command not found.\n", argv[0]);
            exit(1);
        }
    }
    
    child_pid = pid_local; // 최근 자식 프로세스 id 저장
    
    if (!bg) { 
        // 포그라운드 실행: fg_pid 등록 후 waitpid로 자식 종료 또는 중단 대기
        fg_pid = pid_local;
        int status;
        if (Waitpid(pid_local, &status, WUNTRACED) < 0) {
            if (errno != ECHILD)
                unix_error("waitpid error");
        }
        if (WIFSTOPPED(status)) {
            /* 만약 포그라운드 작업 도중 중단되면, 
            백그라운드 job으로 추가 (job 번호는 그대로 유지) */
            int slot = find_empty_job_slot();
            if (slot >= 0) {
                jobs[slot].pid = pid_local;
                jobs[slot].jid = get_new_jid();
                strncpy(jobs[slot].cmdline, cmdline, MAXLINE);
                jobs[slot].status = 0; // Stopped
            }
            printf("[%d]  Stopped  %s", (slot >= 0 ? jobs[slot].jid : 0), cmdline);
        }
        fg_pid = 0;
        child_pid = 0;
    }
    else {
        // 백그라운드 작업: 빈 슬롯에 저장 후 job 번호 할당
        int slot = find_empty_job_slot();
        if (slot >= 0) {
            jobs[slot].pid = pid_local;
            jobs[slot].jid = get_new_jid();
            strncpy(jobs[slot].cmdline, cmdline, MAXLINE);
            jobs[slot].status = 1; // Running
            printf("[%d]  %d\n", jobs[slot].jid, (int)pid_local);
            fflush(stdout);
        }
        else {
            printf("Job list full. Cannot add more background jobs.\n");
        }
    }
    return;
}
/* $end eval */

/* 파이프라인 명령어 처리 함수
파이프 기호를 기준으로 명령어를 좌측, 우측으로 분리하여 재귀적으로 처리함 */
void eval_pipe(char *cmdline) {
    int len = strlen(cmdline);
    if (len > 0 && cmdline[len-1] == '\n')
        cmdline[len-1] = '\0';
    
    char *pipe_pos = strchr(cmdline, '|');
    if (pipe_pos == NULL) { // 파이프가 없으면 일반 eval() 호출
        char newcmd[MAXLINE];
        strcpy(newcmd, cmdline);
        strcat(newcmd, "\n");
        eval(newcmd);
        return;
    }
    
    *pipe_pos = '\0';
    char left[MAXLINE], right[MAXLINE];
    strcpy(left, cmdline); // 파이프 좌측 명령어
    strcpy(right, pipe_pos + 1); // 파이프 우측 명령어(뒤에 오는 부분)
    
    int fd[2];
    Pipe(fd); // 파이프 생성, fd[0]=read, fd[1]=write
    
    pid_t pid_local;
    if ((pid_local = Fork()) == 0) { // 자식 프로세스 생성하여 좌측 명령어 실행
         Close(fd[0]); // 읽기 fd 닫기
         Dup2(fd[1], STDOUT_FILENO); // 표준 출력을 파이프로 redirect
         Close(fd[1]); // 사용 끝난 후 닫음
         
         char new_left[MAXLINE];
         strcpy(new_left, left);
         strcat(new_left, "\n");
         eval(new_left); // 좌측 명령어 실행
         exit(0);
    }
    
    // 부모 프로세스: 우측 명령어 실행을 위해 표준입력 재지정
    Close(fd[1]);
    int saved_stdin = Dup(STDIN_FILENO);
    Dup2(fd[0], STDIN_FILENO); // 기존 표준입력 보존
    Close(fd[0]); // 파이프의 읽기 fd를 표준입력으로
    
    char new_right[MAXLINE];
    strcpy(new_right, right);
    strcat(new_right, "\n");
    eval_pipe(new_right); // 우측 명령어에 대해 재귀 호출
    
    Dup2(saved_stdin, STDIN_FILENO); // 표준입력 복원
    Close(saved_stdin);
    
    int status;
    pid_t ret = waitpid(pid_local, &status, 0);
    if (ret < 0 && errno != ECHILD)
        unix_error("waitpid error in eval_pipe");
}

/* If first arg is a builtin command, run it and return true
내장 명령어 : cd, exit/quit, jobs, bg, fg, kill, & */
int builtin_command(char **argv) {   
    if (!strcmp(argv[0], "cd")) { // cd 명령어 처리
        if (argv[1] == NULL) {
            if (chdir(getenv("HOME")) < 0)
                perror("chdir error");
        }
        else if (chdir(argv[1]) < 0)
            printf("cd: %s: No such directory\n", argv[1]);
        return 1;
    }
    if (!strcmp(argv[0], "exit") || !strcmp(argv[0], "quit")) // exit, quit 처리
        exit(0);
    
    if (!strcmp(argv[0], "jobs")) { // jobs 처리
        // job들을 임시 배열에 모아서 jid 오름차순으로 정렬 후 출력
        job *joblist[MAXJOBS];
        int count = 0;
        for (int i = 0; i < MAXJOBS; i++) {
            if (jobs[i].pid != 0) {
                joblist[count++] = &jobs[i];
            }
        }
        qsort(joblist, count, sizeof(job *), cmp_jobs);
        for (int i = 0; i < count; i++) {
            printf("[%d]  %s  %d  %s", joblist[i]->jid, 
                   (joblist[i]->status == 1) ? "Running" : "Stopped", 
                   joblist[i]->pid, joblist[i]->cmdline);
        }
        return 1;
    }
    if (!strcmp(argv[0], "bg")) { // bg 명령어 처리
        if (argv[1] == NULL) {
            printf("bg command requires a job number\n");
            return 1;
        }
        int jobnum = 0;
        if (argv[1][0] == '%')
            jobnum = atoi(argv[1] + 1);
        else
            jobnum = atoi(argv[1]);
        job *target = find_job_by_jid(jobnum);
        if (target == NULL) {
            printf("Invalid job number\n");
            return 1;
        }
        /* bg 명령 시 저장된 명령어에 &가 없으면 추가 */
        append_ampersand(target->cmdline);
        if (target->cmdline[strlen(target->cmdline)-1] != '\n')
            strcat(target->cmdline, "\n");
        kill(target->pid, SIGCONT);
        printf("[%d]  %s", target->jid, target->cmdline);
        fflush(stdout);
        target->status = 1;
        return 1;
    }
    if (!strcmp(argv[0], "fg")) { // fg 명령어 처리
        if (argv[1] == NULL) {
            printf("fg command requires a job number\n");
            return 1;
        }
        int jobnum = 0;
        if (argv[1][0] == '%')
            jobnum = atoi(argv[1] + 1);
        else
            jobnum = atoi(argv[1]);
        job *target = find_job_by_jid(jobnum);
        if (target == NULL) {
            printf("Invalid job number\n");
            return 1;
        }
        // fg 명령 시 저장된 명령어에 &가 있으면 제거
        remove_ampersand(target->cmdline);
        if (strlen(target->cmdline) > 0 && target->cmdline[strlen(target->cmdline)-1] != '\n')
            strcat(target->cmdline, "\n");
        fg_pid = target->pid;
        child_pid = target->pid;
        kill(target->pid, SIGCONT);
        // fg 시 커맨드 바로 출력 (엔터 없이)
        printf("%s", target->cmdline);
        fflush(stdout);
        int status;
        if (Waitpid(target->pid, &status, WUNTRACED) < 0) {
            if (errno != ECHILD)
                unix_error("waitpid error in fg");
        }
        if (WIFSTOPPED(status)) {
            // fg job이 중단된 경우, job의 status를 stopped(0)로 유지
            target->status = 0;
            // extra 개행 제거
            printf("[%d]  Stopped  %s", target->jid, target->cmdline);
        }
        else {
            // fg job이 실행 완료되면, 해당 slot을 완전히 비움: pid와 jid 모두 0으로 초기화
            target->pid = 0;
            target->jid = 0;
        }
        fg_pid = 0;
        child_pid = 0;
        return 1;
    }
    if (!strcmp(argv[0], "kill")) { // kill 명령어 처리
        if (argv[1] == NULL) {
            printf("kill command requires a job number\n");
            return 1;
        }
        int jobnum = 0;
        if (argv[1][0] == '%')
            jobnum = atoi(argv[1] + 1);
        else
            jobnum = atoi(argv[1]);
        job *target = find_job_by_jid(jobnum);
        if (target == NULL) {
            printf("Invalid job number\n");
            return 1;
        }
        remove_ampersand(target->cmdline);
        if (strlen(target->cmdline) > 0 && target->cmdline[strlen(target->cmdline)-1] != '\n')
            strcat(target->cmdline, "\n");
        kill(target->pid, SIGTERM);
        printf("[%d]  Terminated  %s", target->jid, target->cmdline);
        target->pid = 0;
        target->jid = 0;
        return 1;
    }
    if (!strcmp(argv[0], "&"))
	    return 1;
    return 0;
}

/* $begin parseline */
/**
 * @brief Parse the command line and build the argv array.
 *        인용부호(" " 또는 ' ')로 묶인 인자도 하나의 인자로 인식함.
 * @param buf 수정된 명령줄 입력.
 * @param argv 인자 문자열 배열.
 * @return bg: 백그라운드 실행이면 1, 포어그라운드면 0.
 */
int parseline(char *buf, char **argv) {
    int argc = 0;
    char *p = buf;
    // 끝에 있는 newline 제거
    size_t len = strlen(buf);
    if (len > 0 && buf[len-1] == '\n')
        buf[len-1] = '\0';

    while (*p) {
        // 공백 문자 스킵
        while (*p && isspace((unsigned char)*p))
            p++;
        if (*p == '\0')
            break;
        char *arg;
        if (*p == '\"' || *p == '\'') {
            char quote = *p;
            p++;  // 인용부호 건너뜀
            arg = p;
            while (*p && *p != quote)
                p++;
            if (*p)
                *p++ = '\0'; // 인용부호 종료시 null 문자 삽입
        }
        else {
            arg = p;
            while (*p && !isspace((unsigned char)*p))
                p++;
            if (*p)
                *p++ = '\0';
        }
        argv[argc++] = arg; // 파싱된 인자를 argv 배열에 저장
    }
    argv[argc] = NULL;

    // 마지막 인자가 '&'인 경우 제거하고 bg 플래그 반환
    if (argc > 0 && strcmp(argv[argc-1], "&") == 0) {
        argv[--argc] = NULL;
        return 1;
    }
    return 0;
}
/* $end parseline */

/* Added for job control: csapp 라이브러리에서 제공되지 않는 Pipe와 Dup의 래퍼 함수 */
int Pipe(int fd[2]) { // pipe() 호출 후 에러 처리
    if (pipe(fd) < 0)
        unix_error("pipe error");
    return 0;
}

int Dup(int fd) { // dup() 호출 후 에러 처리
    int dupfd = dup(fd);
    if (dupfd < 0)
        unix_error("dup error");
    return dupfd;
}

/*** Modified sigchld_handler for background job cleanup and update stopped status ***/
// 자식 프로세스가 종료되거나 중단된 경우, 해당 job slot을 비우거나 상태를 업데이트
void sigchld_handler(int s) {
    int olderrno = errno, status;
    pid_t pid_local;
    while ((pid_local = waitpid(-1, &status, WNOHANG | WUNTRACED)) > 0) {
        if (WIFSTOPPED(status)) {
            // fg job에 대해서만 중단 상태 갱신
            if (pid_local == fg_pid) {
                for (int i = 0; i < MAXJOBS; i++) {
                    if (jobs[i].pid == pid_local) {
                        jobs[i].status = 0; // Stopped
                        break;
                    }
                }
            }
        } else {
            /* 자식 프로세스가 종료된 경우 (정상 또는 시그널로 종료)
            해당 job slot을 완전히 비운다 (pid와 jid를 0으로 초기화) */
            for (int i = 0; i < MAXJOBS; i++) {
                if (jobs[i].pid == pid_local) {
                    jobs[i].pid = 0; // slot 비움
                    jobs[i].jid = 0; // jid 초기화
                    break;
                }
            }
        }
    }
    errno = olderrno;
}

/*** Modified sigint_handler and sigtstp_handler ***/
// SIGINT (Ctrl+C)와 SIGTSTP (Ctrl+Z)가 전달되면, 포그라운드 그룹에 시그널을 전달한다.
void sigint_handler(int s) {
    if (fg_pid > 0)
        kill(-fg_pid, SIGINT);
    printf("\n");
    fflush(stdout);
}

void sigtstp_handler(int s) {
    if (fg_pid > 0)
        kill(-fg_pid, SIGTSTP);
    printf("\n");
    fflush(stdout);
}

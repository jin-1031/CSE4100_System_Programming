# Project 1. MyLib

수업에서 제공한 연결 리스트, 해시 테이블, 비트맵 라이브러리를 이용해 표준 입력으로 자료구조를 생성하고 조작하는 프로그램을 구현하였다.

## 구현 내용

[main.c](main.c)는 입력을 명령어, 자료구조 이름, 인자로 구분한다. 같은 종류의 자료구조는 이름 끝의 번호로 구별한다. 예를 들어 `list_push_back list0 4`는 0번 리스트의 끝에 정수 4를 추가한다.

| 자료구조 | 연산 및 처리 방식 |
| --- | --- |
| [연결 리스트](list.c) | 지정한 인덱스까지 노드를 순회한다. 두 노드를 교환할 때는 서로 인접한 경우와 떨어진 경우를 구분해 앞뒤 링크를 변경한다. |
| [해시 테이블](hash.c) | 정수 키로 원소를 삽입하고 검색한다. `hash_apply`로 모든 원소에 제곱 또는 세제곱 연산을 적용한다. |
| [비트맵](bitmap.c) | 지정한 비트를 설정하거나 반전한다. 비트맵을 확장할 때는 기존 비트 값을 유지한다. |

## 빌드 및 실행

`Project1`에서 다음 명령을 실행한다.

```bash
make
./testlib <<'INPUT'
create list list0
list_push_back list0 4
list_push_front list0 10
list_sort list0
dumpdata list0
create hashtable hash0
hash_insert hash0 7
dumpdata hash0
create bitmap bm0 4
bitmap_mark bm0 2
dumpdata bm0
quit
INPUT
```

## 검증 결과

위 명령을 실행한 결과, 세 자료구조의 `dumpdata` 출력이 모두 예상값과 일치하였다.

| 자료구조 | 검증 항목 | 출력 |
| --- | --- | --- |
| 연결 리스트 | 10과 4를 오름차순으로 정렬 | `4 10` |
| 해시 테이블 | 정수 7 삽입 | `7` |
| 비트맵 | 4비트 중 인덱스 2만 설정 | `0010` |

# Project 1. MyLib

표준 입력으로 명령을 받아 연결 리스트, 해시 테이블, 비트맵을 생성하고 조작하는 프로그램이다. 자료구조마다 여러 인스턴스를 만들고 이름 뒤의 숫자로 연산 대상을 구분한다.

## 구현 내용

[main.c](main.c)에서 입력을 명령, 자료구조 이름, 인자로 분리하였다. 예를 들어 `list_push_back list0 4`를 입력하면 `list0`에서 인덱스 0을 추출하고 정수 4를 저장한 노드를 해당 리스트의 끝에 연결한다.

| 자료구조 | 처리 방식 |
| --- | --- |
| [연결 리스트](list.c) | 인덱스에 해당하는 노드를 순회하여 찾는다. 두 노드가 인접한 경우와 떨어진 경우를 구분하여 연결을 교체한다. |
| [해시 테이블](hash.c) | 정수 키의 해시와 비교 함수를 사용한다. 전체 원소에 제곱 또는 세제곱 함수를 적용할 수 있다. |
| [비트맵](bitmap.c) | 지정한 위치의 비트를 설정하거나 반전한다. 기존 데이터를 유지하면서 비트맵을 확장하는 연산을 지원한다. |

## 실행 및 확인

이 디렉터리에서 다음 명령을 실행한다.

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

리스트에 10과 4가 순서대로 저장된 상태에서 정렬한 결과는 `4 10`이었다. 해시 테이블에는 `7`이 남았고, 4비트 중 인덱스 2만 설정한 비트맵은 `0010`으로 출력되었다.

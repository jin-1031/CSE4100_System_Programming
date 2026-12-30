#include "list.h"
#include "hash.h"
#include "bitmap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int extract_index(char *name) {  // 이름에서 인덱스를 추출하는 함수 
	return name[strlen(name) - 1] - '0';  
}

LIST_ELEM* get_list_element(LIST *list, int index) {  // 특정 인덱스까지 리스트를 순회하고 해당 요소를 반환하는 함수  
	LIST_ELEM *elem = list_begin(list);  
	for (int i = 0; i < index; i++) {  
		elem = list_next(elem);  
	}  
	return elem;  
}

int main() {	
	LIST *list = (LIST *)malloc(sizeof(LIST) * 20);
	HASH *hash = (HASH *)malloc(sizeof(HASH) * 20);
	BITMAP *bitmap = (BITMAP *)malloc(sizeof(BITMAP) * 20);

	char input_line[100];
	char **command_token = (char **)malloc(sizeof(char *) * 100);
	while (1){
		fgets(input_line, 100, stdin);
		input_line[strlen(input_line) - 1] = '\0';
		char *str = strtok(input_line, " ");
		int idx = 0;
		while (str != NULL){
			command_token[idx++] = str;
			str = strtok(NULL, " ");
		}

		/*------------------quit------------------*/
		if (strcmp(command_token[0], "quit") == 0) return 0;

		/*------------------create------------------*/
		else if (strcmp(command_token[0], "create") == 0){
			if (strcmp(command_token[1], "list") == 0) list_init(&list[extract_index(command_token[2])]);
			else if (strcmp(command_token[1], "hashtable") == 0) hash_init(&hash[extract_index(command_token[2])], hash_func, hash_compare, NULL);
			else if (strcmp(command_token[1], "bitmap") == 0){
				size_t size = atoi(command_token[3]);
				bitmap[extract_index(command_token[2])] = *bitmap_create(size);
			}
		}

		/*---------------delete------------------*/
		else if (strcmp(command_token[0], "delete") == 0){
			char *name = command_token[1];
			if (name[0] == 'l') list_destroy(&list[extract_index(command_token[1])]);
			else if (name[0] == 'h') hash_destroy(&hash[extract_index(command_token[1])], hash_destroy2);
			else if (name[0] == 'b') bitmap_destroy(&bitmap[extract_index(command_token[1])]);
		}

		/*-------------dumpdata----------------*/
		else if (strcmp(command_token[0], "dumpdata") == 0){
			char *name = command_token[1];
			if (name[0] == 'l'){
				if (list_empty(&list[extract_index(command_token[1])])) continue;
		
				for (LIST_ELEM *cur = list_begin(&list[extract_index(command_token[1])]); cur != list_end(&list[extract_index(command_token[1])]); cur = list_next(cur)){
					LIST_ITEM *item = list_entry(cur, LIST_ITEM, elem);  // 현재 요소를 LIST_ITEM 구조체로 변환  
					printf("%d ", item->data);
				}
				printf("\n");
			}
			else if (name[0] == 'h'){
				if (hash_empty(&hash[extract_index(command_token[1])])) continue;
		
				HASH_ITER it; // 해시 테이블 순회용 반복자 선언  
				hash_first(&it, &hash[extract_index(command_token[1])]); // 해시 테이블 순회를 시작 (첫 번째 요소를 가리킴)  
				while (hash_next(&it)){
					int data = hash_entry(hash_cur(&it), HASH_ITEM, elem)->data; // 현재 해시 요소를 HASH_ITEM 구조체로 변환하여 데이터 추출  
					printf("%d ", data);
				}
				printf("\n");
			}
		
			else if (name[0] == 'b'){
				if ((int)(bitmap_size(&bitmap[extract_index(command_token[1])]) == 0)) continue;
		
				for (int i = 0; i < bitmap_size(&bitmap[extract_index(command_token[1])]); i++){// 비트맵의 모든 비트를 순회하며 값을 출력  
					printf(bitmap_test(&bitmap[extract_index(command_token[1])], i) ? "1" : "0"); // 현재 비트가 1인지 0인지 확인하고 출력
				}
				printf("\n");
			}
		}

		/*--------------list-----------------*/
		else if (strcmp(command_token[0], "list_push_front") == 0) {
			int data = atoi(command_token[2]);
			LIST_ITEM *new = (LIST_ITEM *)malloc(sizeof(LIST_ITEM *));
			new->data = data;
			list_push_front(&list[extract_index(command_token[1])], &(new->elem));
		}
		else if (strcmp(command_token[0], "list_push_back") == 0) {
			int data = atoi(command_token[2]);
			LIST_ITEM *new = malloc(sizeof(LIST_ITEM *));
			new->data = data;
			list_push_back(&list[extract_index(command_token[1])], &(new->elem));
		}
	
		else if (strcmp(command_token[0], "list_insert") == 0) {
			int data = atoi(command_token[3]);
			LIST_ITEM *new = (LIST_ITEM *)malloc(sizeof(LIST_ITEM *));
			new->data = data;

			LIST_ELEM *cur = list_begin(&list[extract_index(command_token[1])]);
			for (int i = 0; i < atoi(command_token[2]); i++)
				cur = list_next(cur);
			list_insert(cur, &(new->elem));
		}

		else if (strcmp(command_token[0], "list_insert_ordered") == 0) {
			int data = atoi(command_token[2]);
			LIST_ITEM *new = (LIST_ITEM *)malloc(sizeof(LIST_ITEM *));
			new->data = data;
			list_insert_ordered(&list[extract_index(command_token[1])], &(new->elem), list_compare, NULL);
		}

		else if (strcmp(command_token[0], "list_splice") == 0) {  
			LIST_ELEM *insert_pos = get_list_element(&list[extract_index(command_token[1])], atoi(command_token[2]));  // 리스트 요소 가져오기  
			LIST_ELEM *splice_start = get_list_element(&list[extract_index(command_token[3])], atoi(command_token[4]));  
			LIST_ELEM *splice_end = get_list_element(&list[extract_index(command_token[3])], atoi(command_token[5]));  
			list_splice(insert_pos, splice_start, splice_end);  // 스플라이스 실행  
		}
	
		else if (strcmp(command_token[0], "list_pop_front") == 0) list_pop_front(&list[extract_index(command_token[1])]);

		else if (strcmp(command_token[0], "list_pop_back") == 0) list_pop_back(&list[extract_index(command_token[1])]);

		else if (strcmp(command_token[0], "list_remove") == 0){
			LIST_ELEM *cur = list_begin(&list[extract_index(command_token[1])]);
			for (int i = 0; i < atoi(command_token[2]); i++)
				cur = list_next(cur);
			list_remove(cur);
		}
	
		else if (strcmp(command_token[0], "list_front") == 0){
			int data = list_entry(list_front(&list[extract_index(command_token[1])]), LIST_ITEM, elem)->data;
			printf("%d\n", data);
		}

		else if (strcmp(command_token[0], "list_back") == 0){
			int data = list_entry(list_back(&list[extract_index(command_token[1])]), LIST_ITEM, elem)->data;
			printf("%d\n", data);
		}

		else if (strcmp(command_token[0], "list_empty") == 0) printf(list_empty(&list[extract_index(command_token[1])]) ? "true\n" : "false\n"); 

		else if (strcmp(command_token[0], "list_size") == 0) printf("%zu\n", list_size(&list[extract_index(command_token[1])]));

		else if (strcmp(command_token[0], "list_max") == 0) {
			int data = list_entry(list_max(&list[extract_index(command_token[1])], list_compare, NULL), LIST_ITEM, elem)->data;
			printf("%d\n", data);
		}
		
		else if (strcmp(command_token[0], "list_min") == 0){
			int data = list_entry(list_min(&list[extract_index(command_token[1])], list_compare, NULL), LIST_ITEM, elem)->data;
			printf("%d\n", data);
		}
		
		else if (strcmp(command_token[0], "list_swap") == 0) {
			LIST_ELEM *element_a = get_list_element(&list[extract_index(command_token[1])], atoi(command_token[2]));  // 필요한 요소 가져오기 
			LIST_ELEM *element_b = get_list_element(&list[extract_index(command_token[1])], atoi(command_token[3]));  

			int diff = atoi(command_token[2]) - atoi(command_token[3]);  // 인덱스 차이에 따라 스왑 방식 결정  
			if (diff == 1) list_swap_adjacent(element_b, element_a);
			else if (diff == -1) list_swap_adjacent(element_a, element_b);
			else list_swap(element_a, element_b);  
		}

		else if (strcmp(command_token[0], "list_shuffle") == 0) list_shuffle(&list[extract_index(command_token[1])]);

		else if (strcmp(command_token[0], "list_reverse") == 0) list_reverse(&list[extract_index(command_token[1])]);

		else if (strcmp(command_token[0], "list_sort") == 0) list_sort(&list[extract_index(command_token[1])], list_compare, NULL);

		else if (strcmp(command_token[0], "list_unique") == 0){
			if (idx == 2)
				list_unique(&list[extract_index(command_token[1])], NULL, list_compare, NULL);
			else
				list_unique(&list[extract_index(command_token[1])], &list[extract_index(command_token[2])], list_compare, NULL);
		}
	
		/*----------------hash----------------*/
		else if (strcmp(command_token[0], "hash_insert") == 0){
			int data = atoi(command_token[2]);
			HASH_ITEM *new = (HASH_ITEM *)malloc(sizeof(HASH_ITEM *));
			new->data = data;
			hash_insert(&hash[extract_index(command_token[1])], &(new->elem));
		}

		else if (strcmp(command_token[0], "hash_delete") == 0){
			int data = atoi(command_token[2]);
			HASH_ITEM *delitem = (HASH_ITEM *)malloc(sizeof(HASH_ITEM *));
			delitem->data = data;
			hash_delete(&hash[extract_index(command_token[1])], &(delitem->elem));
		}

		else if (strcmp(command_token[0], "hash_empty") == 0) printf(hash_empty(&hash[extract_index(command_token[1])]) ? "true\n" : "false\n"); 

		else if (strcmp(command_token[0], "hash_size") == 0) printf("%zu\n", hash_size(&hash[extract_index(command_token[1])]));
	
		else if (strcmp(command_token[0], "hash_clear") == 0) hash_clear(&hash[extract_index(command_token[1])], hash_destroy2);
	
		else if (strcmp(command_token[0], "hash_apply") == 0){
			if (strcmp(command_token[2], "square") == 0)
				hash_apply(&hash[extract_index(command_token[1])], hash_power2);
			else if (strcmp(command_token[2], "triple") == 0)
				hash_apply(&hash[extract_index(command_token[1])], hash_power3);
		}

		else if (strcmp(command_token[0], "hash_find") == 0){
			int data = atoi(command_token[2]);
			HASH_ITEM *finditem = (HASH_ITEM *)malloc(sizeof(HASH_ITEM *));
			finditem->data = data;

			if (hash_find(&hash[extract_index(command_token[1])], &(finditem->elem)) == NULL) continue;
			int finddata = hash_entry(hash_find(&hash[extract_index(command_token[1])], &(finditem->elem)), HASH_ITEM, elem)->data;
			printf("%d\n", finddata);
		}

		else if (strcmp(command_token[0], "hash_replace") == 0){
			int data = atoi(command_token[2]);
			HASH_ITEM *replaceitem = (HASH_ITEM *)malloc(sizeof(HASH_ITEM *));
			replaceitem->data = data;
			hash_replace(&hash[extract_index(command_token[1])], &(replaceitem->elem));
		}

		/*----------------------- bitmap-----------------------------*/
		else if (strcmp(command_token[0], "bitmap_test") == 0) printf(bitmap_test(&bitmap[extract_index(command_token[1])], atoi(command_token[2])) ? "true\n" : "false\n"); 

		else if (strcmp(command_token[0], "bitmap_mark") == 0) bitmap_mark(&bitmap[extract_index(command_token[1])], atoi(command_token[2]));
	
		else if (strcmp(command_token[0], "bitmap_contains") == 0) {
			bool fact = !strcmp(command_token[4], "true");
			printf(bitmap_contains(&bitmap[extract_index(command_token[1])], atoi(command_token[2]), atoi(command_token[3]), fact) ? "true\n" : "false\n"); 
		}
		
		else if (strcmp(command_token[0], "bitmap_all") == 0) printf(bitmap_all(&bitmap[extract_index(command_token[1])], atoi(command_token[2]), atoi(command_token[3]))? "true\n" : "false\n"); 

		else if (strcmp(command_token[0], "bitmap_any") == 0) printf(bitmap_any(&bitmap[extract_index(command_token[1])], atoi(command_token[2]), atoi(command_token[3])) ? "true\n" : "false\n"); 

		else if (strcmp(command_token[0], "bitmap_none") == 0) printf(bitmap_none(&bitmap[extract_index(command_token[1])], atoi(command_token[2]), atoi(command_token[3])) ? "true\n" : "false\n"); 

		else if (strcmp(command_token[0], "bitmap_count") == 0){
			bool fact = !strcmp(command_token[4], "true");
			printf("%zu\n", bitmap_count(&bitmap[extract_index(command_token[1])], atoi(command_token[2]), atoi(command_token[3]), fact));
		}
		
		else if (strcmp(command_token[0], "bitmap_dump") == 0) bitmap_dump(&bitmap[extract_index(command_token[1])]);
	
		else if (strcmp(command_token[0], "bitmap_expand") == 0) bitmap_expand(&bitmap[extract_index(command_token[1])], atoi(command_token[2]));
		
		else if (strcmp(command_token[0], "bitmap_set") == 0){
			bool fact = !strcmp(command_token[3], "true");
			bitmap_set(&bitmap[extract_index(command_token[1])], atoi(command_token[2]), fact); 
		}

		else if (strcmp(command_token[0], "bitmap_reset") == 0) bitmap_reset(&bitmap[extract_index(command_token[1])], atoi(command_token[2]));
		
		else if (strcmp(command_token[0], "bitmap_set_multiple") == 0){
			bool fact = !strcmp(command_token[4], "true");
			bitmap_set_multiple(&bitmap[extract_index(command_token[1])], atoi(command_token[2]), atoi(command_token[3]), fact);
		}

		else if (strcmp(command_token[0], "bitmap_set_all") == 0){
			bool fact = !strcmp(command_token[2], "true");
			bitmap_set_all(&bitmap[extract_index(command_token[1])], fact);
		}
		
		else if (strcmp(command_token[0], "bitmap_scan") == 0){
			bool fact = !strcmp(command_token[4], "true");
			printf("%zu\n", bitmap_scan(&bitmap[extract_index(command_token[1])], atoi(command_token[2]), atoi(command_token[3]), fact));
		}

		else if (strcmp(command_token[0], "bitmap_flip") == 0) bitmap_flip(&bitmap[extract_index(command_token[1])], atoi(command_token[2]));

		else if (strcmp(command_token[0], "bitmap_scan_and_flip") == 0){
			bool fact = !strcmp(command_token[4], "true");
			printf("%zu\n", bitmap_scan_and_flip(&bitmap[extract_index(command_token[1])], atoi(command_token[2]), atoi(command_token[3]), fact));
		}
		
		else if (strcmp(command_token[0], "bitmap_size") == 0) printf("%zu\n", bitmap_size(&bitmap[extract_index(command_token[1])]));
	}
}
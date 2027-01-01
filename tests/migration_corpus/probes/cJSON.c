#include "cJSON.h"
#include <stdio.h>
int main(void) {
    cJSON *doc = cJSON_Parse("{\"n\":42}");
    cJSON *n = cJSON_GetObjectItem(doc, "n");
    if (!cJSON_IsNumber(n)) return 1;
    printf("JSON %d\n", n->valueint);
    cJSON_Delete(doc);
    return 0;
}

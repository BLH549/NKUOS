#include <stdio.h>
#include <ulib.h>

int zero;

/* 课程评分用例，意在观察硬件有符号除零的结果。
 * C 中整数除以零是未定义行为，具体输出取决于编译结果。 */
int
main(void) {
    cprintf("value is %d.\n", 1 / zero);
    panic("FAIL: T.T\n");
}


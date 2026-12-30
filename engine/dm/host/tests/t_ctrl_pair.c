#include "../ctrl_pair.h"
#include <stdio.h>
static int checks, failures;
#define CHECK(c) do { checks++; if(!(c)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#c);failures++;} } while(0)
int main(void) {
    pair_queue q={0};
#define FIND(n) pair_found(&q,n,5,2,0,0,PAD_XBOX,1)
    CHECK(!FIND(1)); pair_enable(&q,1,0); q.scan++;
    pair_device *known=pair_found(&q,1,5,2,1,0,PAD_PS4,1);
    CHECK(known && known->paired && known->state==PAIR_QUEUED);
    pair_scan_done(&q,0); CHECK(!pair_next(&q) && !pair_find(&q,1));
    CHECK(!pair_found(&q,1,5,2,1,1,PAD_PS4,1));
    CHECK(!pair_found(&q,1,5,0x22,1,0,PAD_PS4,1));
    CHECK(!pair_found(&q,1,5,0x31,1,0,PAD_PS4,1));
    CHECK(!pair_found(&q,1,4,2,1,0,PAD_PS4,1));
    CHECK(!pair_found(&q,2,5,1,0,1,PAD_XBOX,1));
    CHECK(!pair_found(&q,3,4,1,0,0,PAD_XBOX,1));
    CHECK(!pair_found(&q,4,5,0x12,0,0,PAD_XBOX,1));
    pair_device *a=FIND(5),*b=pair_found(&q,6,5,1,0,0,PAD_PRO,2);
    CHECK(a && b && FIND(5)==a && pair_next(&q)==a);
    pair_display screen=pair_display_now(&q,2);
    CHECK(screen.count==2 && screen.kind==PAD_XBOX && !screen.connected);
    CHECK(!pair_begin(&q,b,0)); CHECK(pair_begin(&q,a,0)); CHECK(!pair_next(&q));
    pair_finished(&q,5,1); CHECK(a->state==PAIR_WAIT_INPUT && !pair_next(&q));
    CHECK(!pair_display_now(&q,3).connected);
    pair_input(&q,77);CHECK(a->state==PAIR_WAIT_INPUT);
    pair_input(&q,5);CHECK(a->state==PAIR_READY && pair_next(&q)==b);
    CHECK(pair_display_now(&q,3).connected==1 && pair_display_now(&q,3).kind==PAD_PRO);
    CHECK(!pair_begin(&q,b,1) && !pair_next(&q));
    a=FIND(7);CHECK(pair_begin(&q,a,0));pair_finished(&q,7,0);CHECK(a->state==PAIR_FAILED);
    q.scan++;CHECK(FIND(7)==a && !pair_next(&q));pair_scan_done(&q,1);
    q.scan++;pair_scan_done(&q,0);CHECK(!pair_next(&q)&&pair_find(&q,7));
    pair_scan_done(&q,1);CHECK(!pair_find(&q,7) && pair_display_now(&q,32).failed);
    a=FIND(7);CHECK(pair_begin(&q,a,0));pair_tick(&q,30.99);CHECK(a->state==PAIR_TRYING);
    pair_tick(&q,31);CHECK(a->state==PAIR_FAILED && !pair_next(&q));
    b=FIND(8);CHECK(pair_begin(&q,b,0));pair_enable(&q,0,0);
    pair_finished(&q,8,1);pair_input(&q,8);CHECK(!pair_next(&q) && b->state==PAIR_SKIP);
    pair_enable(&q,1,0);CHECK(FIND(8)==b && !pair_next(&q));
    a=FIND(9);q.scan++;pair_scan_done(&q,1);CHECK(a->state==PAIR_FAILED);
    pair_enable(&q,1,2);CHECK(!FIND(10));pair_enable(&q,1,1);CHECK(!FIND(11));
    for (int air=0;air<=2;air++) {
        pair_enable(&q,1,0); a=FIND(12+air); CHECK(pair_begin(&q,a,0));
        pair_enable(&q,air!=0,air); // sleep, powered off, permission lost
        pair_finished(&q,12+air,1); pair_input(&q,12+air);
        CHECK(!pair_allowed(&q) && !pair_next(&q) && a->state==PAIR_SKIP);
    }
    printf("t_ctrl_pair: %d checks, %d failed\n",checks,failures);return failures!=0;
}

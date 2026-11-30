#include <assert.h>
#include <stdlib.h>

static unsigned allocations, releases;

static void *count_realloc(void *old, size_t size)
{
    int first = old == NULL;
    void *result = realloc(old, size);
    if (first && result)
        ++allocations;
    return result;
}

static void count_free(void *ptr)
{
    if (ptr)
        ++releases;
    free(ptr);
}

#define realloc count_realloc
#define free count_free
#define main fixture_main
#include "optional_cleanup_generated.h"
#undef main
#undef free
#undef realloc

int main(void)
{
    assert(fixture_main(0, NULL) == 0);
    assert(allocations == 19 && releases == 19);
}

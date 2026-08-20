#include <stdio.h>
#include <stdlib.h>
#include "framework.h"
#include "memory_stats.h"

int main() {
    printf("=== Testing Memory Statistics Module ===\n");

    // 初始化内存统计
    memory_stats_init();
    memory_stats_enable_tracking(true);
    memory_stats_enable_leak_detection(true);

    printf("1. Creating framework...\n");
    Framework* framework = framework_create();
    if (!framework) {
        printf("Error: Failed to create framework\n");
        return 1;
    }

    printf("2. Printing initial statistics...\n");
    memory_stats_print_stats();

    printf("3. Creating PNG decoder...\n");
    Decoder* png_decoder = framework_create_decoder(framework, PROTOCOL_PNG);
    if (png_decoder) {
        printf("PNG decoder created successfully\n");
        framework_destroy_decoder(framework, png_decoder);
        printf("PNG decoder destroyed\n");
    }

    printf("4. Creating GIF decoder...\n");
    Decoder* gif_decoder = framework_create_decoder(framework, PROTOCOL_GIF);
    if (gif_decoder) {
        printf("GIF decoder created successfully\n");
        framework_destroy_decoder(framework, gif_decoder);
        printf("GIF decoder destroyed\n");
    }

    printf("5. Printing category statistics...\n");
    memory_stats_print_by_category();

    printf("6. Destroying framework...\n");
    framework_destroy(framework);

    printf("7. Final statistics and leak detection...\n");
    memory_stats_print_stats();
    memory_stats_report_leaks();

    memory_stats_shutdown();

    printf("=== Test completed ===\n");
    return 0;
}
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <termios.h>
#include <fcntl.h>

#define HWMON_PATH "/sys/class/hwmon"
#define MAX_CORES 256

typedef struct {
    double temp;
} CoreTemp;

typedef struct {
    unsigned long long user, nice, system, idle, iowait, irq, softirq, steal;
} CpuStat;

int numCores = 0;
CoreTemp temps[MAX_CORES];

// Enable non-blocking input mode
void enableNonBlockingInput() {
    struct termios t;
    tcgetattr(STDIN_FILENO, &t);
    t.c_lflag &= ~(ICANON | ECHO); // Disable canonical mode and echo
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
    fcntl(STDIN_FILENO, F_SETFL, O_NONBLOCK);
}

// Restore normal terminal mode
void disableNonBlockingInput() {
    struct termios t;
    tcgetattr(STDIN_FILENO, &t);
    t.c_lflag |= (ICANON | ECHO);
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
    fcntl(STDIN_FILENO, F_SETFL, 0);
}

// Read CPU stats from /proc/stat
int readCpuStats(CpuStat stats[MAX_CORES]) {
    FILE *fp = fopen("/proc/stat", "r");
    if (!fp) return 0;

    char line[256];
    int count = 0;

    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, "cpu", 3) != 0) break;
        if (strncmp(line, "cpu ", 4) == 0) continue; // skip total

        CpuStat s = {0};
        sscanf(line, "cpu%d %llu %llu %llu %llu %llu %llu %llu %llu",
               &count, &s.user, &s.nice, &s.system, &s.idle,
               &s.iowait, &s.irq, &s.softirq, &s.steal);
        stats[count] = s;
        count++;
    }

    fclose(fp);
    return count;
}

// Calculate CPU usage percentage
double calcCpuUsage(const CpuStat *prev, const CpuStat *curr) {
    unsigned long long prevIdle = prev->idle + prev->iowait;
    unsigned long long currIdle = curr->idle + curr->iowait;

    unsigned long long prevTotal = prev->user + prev->nice + prev->system +
                                   prev->idle + prev->iowait + prev->irq + prev->softirq + prev->steal;
    unsigned long long currTotal = curr->user + curr->nice + curr->system +
                                   curr->idle + curr->iowait + curr->irq + curr->softirq + curr->steal;

    unsigned long long totalDiff = currTotal - prevTotal;
    unsigned long long idleDiff = currIdle - prevIdle;

    if (totalDiff == 0) return 0.0;
    return (100.0 * (totalDiff - idleDiff)) / totalDiff;
}

void getUptime(char *buf, size_t size) {
    double uptime_seconds = 0.0;
    FILE *fp = fopen("/proc/uptime", "r");
    if (fp) {
        fscanf(fp, "%lf", &uptime_seconds);
        fclose(fp);
    }

    int days = (int)(uptime_seconds / 86400);
    int hours = ((int)uptime_seconds % 86400) / 3600;
    int minutes = ((int)uptime_seconds % 3600) / 60;
    int seconds = (int)uptime_seconds % 60;

    if (days > 0)
        snprintf(buf, size, "%dd %02dh %02dm %02ds", days, hours, minutes, seconds);
    else
        snprintf(buf, size, "%02dh %02dm %02ds", hours, minutes, seconds);
}

// Read CPU core temperatures
void readCoreTemps() {
    DIR *dir = opendir(HWMON_PATH);
    if (!dir) return;

    struct dirent *entry;
    char path[256], tempPath[256];
    double temp;
    numCores = 0;

    while ((entry = readdir(dir)) != NULL && numCores < MAX_CORES) {
        if (strncmp(entry->d_name, "hwmon", 5) == 0) {
            snprintf(path, sizeof(path), "%s/%s", HWMON_PATH, entry->d_name);
            DIR *subdir = opendir(path);
            if (!subdir) continue;

            struct dirent *subentry;
            while ((subentry = readdir(subdir)) != NULL && numCores < MAX_CORES) {
                if (strncmp(subentry->d_name, "temp", 4) == 0 && strstr(subentry->d_name, "_input")) {
                    snprintf(tempPath, sizeof(tempPath), "%s/%s", path, subentry->d_name);
                    FILE *ftemp = fopen(tempPath, "r");
                    if (ftemp && fscanf(ftemp, "%lf", &temp) == 1) {
                        temp /= 1000.0;
                        temps[numCores++].temp = temp;
                        fclose(ftemp);
                    }
                }
            }
            closedir(subdir);
        }
    }
    closedir(dir);
}

// Terminal UI helpers
void clearScreen() {
    printf("\033[2J\033[1;1H");
}

void colorTemp(double t) {
    if (t < 40) printf("\033[32m");
    else if (t < 70) printf("\033[33m");
    else printf("\033[31m");
}

void colorUsage(double u) {
    if (u < 40) printf("\033[32m");
    else if (u < 80) printf("\033[33m");
    else printf("\033[31m");
}

void drawBar(double val) {
    int len = (int)(val / 2);
    if (len > 50) len = 50;
    for (int i = 0; i < len; i++) printf("#");
    for (int i = len; i < 50; i++) printf(" ");
}

int main() {
    CpuStat prev[MAX_CORES], curr[MAX_CORES];
    int coresDetected = readCpuStats(prev);
    sleep(1);

    enableNonBlockingInput();

    while (1) {
        char c = getchar();
        if (c == 'q' || c == 'Q') break;

        coresDetected = readCpuStats(curr);
        readCoreTemps();

        char uptimeStr[64];
        getUptime(uptimeStr, sizeof(uptimeStr));

        clearScreen();
        printf("=== CPU Core Monitor ===  (press 'q' to quit)\n\n");
        printf("Uptime: %s\n\n", uptimeStr);

        for (int i = 0; i < coresDetected; i++) {
            double usage = calcCpuUsage(&prev[i], &curr[i]);
            double temp = (i < numCores) ? temps[i].temp : 0.0;

            printf("Core %-2d | ", i);
            colorTemp(temp);
            printf("Temp: %5.1f°C\033[0m | ", temp);
            colorUsage(usage);
            printf("Usage: %5.1f%% ", usage);
            printf("[");
            drawBar(usage);
            printf("]\033[0m\n");
        }

        fflush(stdout);
        memcpy(prev, curr, sizeof(curr));
        sleep(1);
    }

    disableNonBlockingInput();
    printf("\nExiting...\n");
    return 0;
}
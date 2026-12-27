#include "dual.hpp"

#include "hardware.hpp"

namespace {
void (*sharedJob)(int cpu);
uint16_t lastCommand;

bool slaveFinished() { return readComm(kCompleted) == lastCommand; }
}  // namespace

bool runOnBoth(void (*job)(int cpu)) {
    sharedJob = job;
    reg16(kCommand) = ++lastCommand;  // 番号が変わるのが開始の合図
    purgeCache();
    job(0);
    const bool slaveWasFaster = slaveFinished();
    while (!slaveFinished()) {}
    purgeCache();  // スレーブが書いた結果を読めるようにする
    return slaveWasFaster;
}

// startup.S から呼ばれるスレーブ側の入口
extern "C" void slave_main() {
    uint16_t done = 0;
    reg16(kCompleted) = done;
    for (;;) {
        const uint16_t command = readComm(kCommand);
        if (command == done) continue;
        purgeCache();
        sharedJob(1);
        done = command;
        reg16(kCompleted) = done;
    }
}

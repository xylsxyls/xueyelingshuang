#pragma once
#include <stdint.h>

// Test-only POSIX supervisor protocol. Never serialize this local pipe record onto a network.
// Each supervisor owns one still-waitable group leader and keeps it unreaped until its
// inherited lifetime pipe reaches EOF. Nested supervisors retain their ancestor pipes.
// Supported children preserve these descriptors and do not deliberately leave their group.
// Node launchers must explicitly inherit NET_GATEWAY_TEST_LIFETIME_FDS.
enum NetTestSupervisorKind
{
    // Root target was spawned and is retained as the process-group anchor.
    NET_TEST_SUPERVISOR_STARTED = 1,
    // Root exit status was observed with WNOWAIT, without releasing its PID.
    NET_TEST_SUPERVISOR_EXITED = 2,
    // Every lifetime writer closed, no live group member remains, root reaped.
    NET_TEST_SUPERVISOR_DRAINED = 3,
    // Ownership, protocol, or cleanup failed; EOF cannot replace this state.
    NET_TEST_SUPERVISOR_FAILED = 4
};

struct NetTestSupervisorMessage
{
    // Local protocol discriminator, native byte order within one machine only.
    uint32_t m_magic;
    // One NetTestSupervisorKind value.
    uint32_t m_kind;
    // STARTED carries root PID; EXITED carries exit code or negative signal.
    int32_t m_value;
    // Zero for valid status records; errno-style failure detail otherwise.
    int32_t m_error;
};

// The record is local IPC, never a gateway wire format.
static const uint32_t kNetTestSupervisorMagic = UINT32_C(0x4e545331);
// Comma-separated fd:device:inode identities, at most 64 owning ancestors.
static const char kNetTestLifetimeEnv[] = "NET_GATEWAY_TEST_LIFETIME_FDS";
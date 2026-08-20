#ifndef SHM_WRITER_H
#define SHM_WRITER_H

#include "shared_memory_protocol.h"
#include "protocol_dispatcher.h"
#include "packet_capture.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ShmWriter ShmWriter;

/* 创建共享内存写端 (CreateFileMapping + MapViewOfFile + CreateMutex) */
ShmWriter* shm_writer_create(void);

/* 销毁共享内存写端 */
void shm_writer_destroy(ShmWriter* w);

/* 快照当前数据到共享内存 (在定时器线程中调用) */
void shm_writer_update(ShmWriter* w,
                        const ProtocolDispatcher* disp,
                        const PacketCapture* cap);

#ifdef __cplusplus
}
#endif

#endif /* SHM_WRITER_H */

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "abox_boot_v2.h"
#include "abox_mqtt_idem_ufs.h"

enum {
    LEGACY_SIZE = 600, DEFAULT_SLOTS = 2, MAX_SLOTS = 8, RESPONSE_CAPACITY = 128,
    WORKSPACE_SIZE = 60 + MAX_SLOTS * (108 + RESPONSE_CAPACITY),
    HEADER_SIZE = 16, OVERHEAD = 20, PAYLOAD_HEADER = 39, ENTRY_BYTES = 107,
    EMPTY_SIZE = OVERHEAD + PAYLOAD_HEADER + DEFAULT_SLOTS
};
typedef struct { uint8_t bytes[WORKSPACE_SIZE]; size_t size; int exists; } File;
typedef struct {
    File files[2]; ABoxUfsRequest request;
    uint64_t operation;
    unsigned reads, writes, cut_write, marks;
    size_t prefix, write_bytes, read_bytes, read_requested;
    int initialized, leased, busy, io_error, pending;
} Disk;
typedef struct {
    Disk disk;
    ABoxMqttIdemUfs store;
    ABoxMqttIdemEntry entries[MAX_SLOTS];
    uint8_t responses[MAX_SLOTS*RESPONSE_CAPACITY],workspace[WORKSPACE_SIZE];
    uint64_t mono;
    unsigned effects;
} Fixture;
static const char response[]="{\"version\":\"4.0\",\"timestamp\":1234,\"data\":{\"requestId\":\"on1\",\"code\":200,\"msg\":\"OK\"}}";
static uint8_t digest[32]={7};
static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
static void put32(uint8_t *p, uint32_t value)
{
    for (unsigned i=0;i<4;++i) p[i]=(uint8_t)(value>>(8U*i));
}
static void seal(File *f)
{
    put32(f->bytes+4,(uint32_t)f->size);
    put32(f->bytes+f->size-4U,ABoxBootV2_Crc32(f->bytes,(uint32_t)(f->size-4U)));
}
static void pad_legacy(File *f)
{
    size_t payload_end=HEADER_SIZE+get32(f->bytes+12);
    assert(f->exists && payload_end+4U==f->size && f->size<=LEGACY_SIZE);
    memset(f->bytes+payload_end,0,LEGACY_SIZE-payload_end);
    f->size=LEGACY_SIZE;
    seal(f);
}
static int start(void *context,const ABoxUfsRequest *r,uint64_t *operation)
{
    Disk *d=context;
    assert(!d->pending); d->request=*r; d->pending=1; *operation=++d->operation; return 1;
}
static ABoxAsyncStatus poll(void *context,uint64_t operation,uint32_t *transferred)
{
    Disk *d=context; assert(operation==d->operation && d->pending); d->pending=0;
    File *f=&d->files[strstr(d->request.path,"-b") ? 1 : 0];
    if (d->io_error) return ABOX_ASYNC_ERROR;
    if (d->request.operation==ABOX_UFS_UPLOAD) {
        size_t size=d->request.size;
        if (++d->writes==d->cut_write) size=d->prefix;
        assert(size<=d->request.size && size<sizeof(f->bytes)); f->exists=1; f->size=size;
        d->write_bytes+=size;
        memcpy(f->bytes,d->request.data,size); *transferred=(uint32_t)size;
        return size==d->request.size ? ABOX_ASYNC_OK : ABOX_ASYNC_ERROR;
    }
    ++d->reads;
    d->read_requested+=d->request.size;
    if (!f->exists) return ABOX_ASYNC_NOT_FOUND;
    size_t size=f->size<d->request.size ? f->size : d->request.size;
    d->read_bytes+=size;
    memcpy(d->request.data,f->bytes,size); *transferred=(uint32_t)size;
    return size==d->request.size ? ABOX_ASYNC_OK : ABOX_ASYNC_TRUNCATED;
}
static int cancel(void *context,uint64_t operation)
{ Disk *d=context; assert(operation==d->operation);d->pending=0;return 1; }
static int initialized(void *context) { return ((Fixture *)context)->disk.initialized; }
static int mark(void *context)
{
    Disk *d=&((Fixture *)context)->disk;
    ++d->marks; d->initialized=1; return 1;
}
static int acquire(void *context)
{ Fixture *f=context; if (f->disk.busy || f->disk.leased) return 0; f->disk.leased=1;return 1; }
static void release(void *context)
{ Fixture *f=context; assert(f->disk.leased);f->disk.leased=0; }
static void init_slots(Fixture *f, size_t slots)
{
    ABoxEc800UfsPort files={&f->disk,start,poll,cancel};
    ABoxMqttIdemUfsPort resources={f,initialized,mark,acquire,release};
    f->disk.pending=f->disk.leased=0;
    size_t capacity=slots==DEFAULT_SLOTS ? LEGACY_SIZE+1U : 60U+slots*(108U+RESPONSE_CAPACITY);
    assert(ABoxMqttIdemUfs_Init(&f->store,"device",f->entries,slots,f->responses,RESPONSE_CAPACITY,
        &files,&resources,"UFS:idem-a.bin","UFS:idem-b.bin",f->workspace,capacity));
}
static void boot_slots(Fixture *f, size_t slots)
{
    init_slots(f,slots);
    assert(ABoxMqttIdemUfs_Load(&f->store,f->mono));
}
static void boot(Fixture *f) { boot_slots(f,DEFAULT_SLOTS); }
static void tick(Fixture *f) { ABoxMqttIdemUfs_Poll(&f->store,++f->mono); }
static void settled(Fixture *f)
{
    size_t slots=f->store.cache.count;
    for (unsigned i=0;i<200 && (!f->store.loaded || f->store.cache.active<slots);++i) {
        tick(f); if (ABoxUfsJournal_Status(&f->store.journal)<0) return;
    }
    assert(f->store.loaded && f->store.cache.active==slots && !f->disk.leased);
}
static ABoxClockSnapshot clock_now(Fixture *f)
{
    ABoxClockSnapshot clock={0};clock.quality=ABOX_CLOCK_SYNCHRONIZED;
    clock.utc_ms=1770186088333ULL+f->mono;clock.mono_ms=f->mono;clock.error_ms=1;return clock;
}
static void begin_for(Fixture *f,const char *id,size_t *index,uint64_t ttl)
{
    ABoxClockSnapshot clock=clock_now(f);
    assert(ABoxMqttIdem_Begin(&f->store.cache,id,digest,clock.utc_ms+ttl,&clock,index)==200);
    assert(ABoxMqttIdem_TakeExecutable(&f->store.cache,*index,&clock)==4003);
}
static void begin(Fixture *f,const char *id,size_t *index) { begin_for(f,id,index,5000); }
static void act(Fixture *f,size_t index)
{
    ABoxClockSnapshot clock=clock_now(f);
    assert(ABoxMqttIdem_TakeExecutable(&f->store.cache,index,&clock)==200);++f->effects;
    assert(ABoxMqttIdem_TakeExecutable(&f->store.cache,index,&clock)==4003);
    assert(ABoxMqttIdem_Complete(&f->store.cache,index,response,strlen(response)));
    assert(!ABoxMqttIdem_Response(&f->store.cache,index,NULL));
}
static void basic(void)
{
    Fixture f={0};size_t index,other;boot(&f);
    assert(ABoxMqttIdem_Find(&f.store.cache,"on1",digest,&index)==ABOX_IDEM_UNAVAILABLE);
    settled(&f); assert(f.disk.initialized && f.disk.files[0].exists && f.disk.files[1].exists);
    begin(&f,"on1",&index);settled(&f);act(&f,index);settled(&f);
    assert(!strcmp(ABoxMqttIdem_Response(&f.store.cache,index,NULL),response));
    uint8_t snapshot[LEGACY_SIZE];size_t size;
    assert(ABoxMqttIdem_Encode(&f.store.cache,snapshot,sizeof(snapshot),&size));
    snapshot[size-1U]=255; /* Malformed second entry must hide the valid first prefix. */
    assert(!ABoxMqttIdem_Restore(&f.store.cache,snapshot,size,f.mono));
    assert(ABoxMqttIdem_Find(&f.store.cache,"on1",digest,&index)==ABOX_IDEM_UNAVAILABLE);
    boot(&f);settled(&f);
    assert(ABoxMqttIdem_Find(&f.store.cache,"on1",digest,&index)==ABOX_IDEM_REPLAY && f.effects==1);
    size=f.disk.files[0].size++;
    /* A CRC-valid prefix with an extra byte loses to the intact mirror. */
    boot(&f);settled(&f);assert(f.disk.files[0].size==size && f.disk.files[1].size==size);
    assert(ABoxMqttIdem_Find(&f.store.cache,"on1",digest,&index)==ABOX_IDEM_REPLAY);
    uint8_t changed[32]={8}; assert(ABoxMqttIdem_Find(&f.store.cache,"on1",changed,&other)==ABOX_IDEM_CONFLICT);
    begin(&f,"on2",&other);settled(&f);
    /* Reserved request survives reboot, but is never resumed. */
    boot(&f);settled(&f);
    assert(ABoxMqttIdem_Find(&f.store.cache,"on2",digest,&other)==ABOX_IDEM_UNCERTAIN);
    ABoxClockSnapshot clock=clock_now(&f);
    assert(ABoxMqttIdem_Begin(&f.store.cache,"on3",digest,clock.utc_ms+5000,&clock,&other)==4003);
    clock.quality=ABOX_CLOCK_UNTRUSTED;
    assert(ABoxMqttIdem_Find(&f.store.cache,"on1",digest,&index)==ABOX_IDEM_REPLAY);
    assert(!strcmp(ABoxMqttIdem_Response(&f.store.cache,index,NULL),response));
    clock=clock_now(&f);clock.utc_ms+=700000;clock.mono_ms+=700000;
    assert(ABoxMqttIdem_Begin(&f.store.cache,"on3",digest,clock.utc_ms+5000,&clock,&other)==200);
    settled(&f);
    clock.utc_ms=f.entries[other].expires_at;
    assert(ABoxMqttIdem_TakeExecutable(&f.store.cache,other,&clock)==4005);
    puts("PASS persistent first response, conflict, capacity/protection and interrupted reservation");
}
static void recover_and_check(Fixture *f)
{
    size_t index;f->disk.cut_write=0;boot(f);settled(f);
    ABoxMqttIdemMatch match=ABoxMqttIdem_Find(&f->store.cache,"on1",digest,&index);
    if (match==ABOX_IDEM_NEW) { begin(f,"on1",&index);settled(f);act(f,index);settled(f); }
    else assert(match==ABOX_IDEM_UNCERTAIN || match==ABOX_IDEM_REPLAY);
    assert(f->effects<=1);
}
static void cuts(void)
{
    unsigned cases=0;
    for (unsigned boundary=0;boundary<64;++boundary) {
        Fixture f={0};size_t index;boot(&f);settled(&f);begin(&f,"on1",&index);
        for (unsigned i=0;i<boundary;++i) {
            tick(&f);
            if (f.entries[index].state==ABOX_IDEM_PREPARED) act(&f,index);
        }
        recover_and_check(&f);++cases;
    }
    /* Every prefix of each of the two compact PREPARED and two FINAL snapshots. */
    for (unsigned write=1;write<=4;++write) {
        size_t size=EMPTY_SIZE+ENTRY_BYTES+(write>2 ? strlen(response) : 0U);
        for (size_t prefix=0;prefix<size;++prefix) {
            Fixture f={0};size_t index;boot(&f);settled(&f);
            f.disk.writes=0;f.disk.cut_write=write;f.disk.prefix=prefix;begin(&f,"on1",&index);
            for (unsigned i=0;i<150;++i) {
                tick(&f);
                if (f.entries[index].state==ABOX_IDEM_PREPARED) act(&f,index);
                if (ABoxUfsJournal_Status(&f.store.journal)<0 || f.entries[index].state==ABOX_IDEM_FINAL) break;
            }
            assert(ABoxUfsJournal_Status(&f.store.journal)<0);
            recover_and_check(&f);++cases;
        }
    }
    printf("PASS %u compact reset/write-prefix cuts: no second physical dispatch\n",cases);
}
static void legacy_cuts(void)
{
    Fixture original={0};
    size_t index;
    unsigned cases=0;
    boot(&original); settled(&original);
    unsigned initial_writes=original.disk.writes;
    begin(&original,"on1",&index);
    /* Recreate every legacy torn file on disk after the corresponding write.
     * A legacy prefix can be longer than a complete compact upload. */
    for (unsigned write=1;write<=4;++write) {
        for (unsigned i=0;i<150 && original.disk.writes<initial_writes+write;++i) {
            tick(&original);
            if (original.entries[index].state==ABOX_IDEM_PREPARED) act(&original,index);
        }
        assert(original.disk.writes==initial_writes+write);
        unsigned slot=original.store.journal.slot;
        File legacy[2]={original.disk.files[0],original.disk.files[1]};
        pad_legacy(&legacy[0]); pad_legacy(&legacy[1]);
        for (size_t prefix=0;prefix<LEGACY_SIZE;++prefix) {
            Fixture cold={0};
            cold.disk.files[0]=legacy[0]; cold.disk.files[1]=legacy[1];
            cold.disk.files[slot].size=prefix;
            cold.disk.initialized=original.disk.initialized;
            cold.effects=original.effects;
            recover_and_check(&cold); ++cases;
        }
    }
    printf("PASS %u legacy write-prefix cuts: no second physical dispatch\n",cases);
}
static void failures(void)
{
    Fixture f={0};size_t index;
    assert(!ABoxMqttIdemUfs_Init(&f.store,NULL,NULL,0,NULL,0,NULL,NULL,NULL,NULL,NULL,0));
    assert(!ABoxMqttIdemUfs_Load(&f.store,0));ABoxMqttIdemUfs_Poll(&f.store,1);
    assert(ABoxMqttIdem_Find(&f.store.cache,"x",digest,&index)==ABOX_IDEM_UNAVAILABLE);
    boot(&f);settled(&f);
    ++f.disk.files[0].size; ++f.disk.files[1].size; boot(&f);settled(&f);
    assert(ABoxUfsJournal_Status(&f.store.journal)<0 && !f.disk.leased);
    assert(ABoxMqttIdem_Find(&f.store.cache,"x",digest,&index)==ABOX_IDEM_UNAVAILABLE);
    memset(&f,0,sizeof(f));boot(&f);settled(&f);
    f.disk.files[0].bytes[0]^=1;f.disk.files[1].bytes[0]^=1;boot(&f);settled(&f);
    assert(ABoxUfsJournal_Status(&f.store.journal)<0 && !f.disk.leased);
    memset(&f,0,sizeof(f));f.disk.initialized=1;boot(&f);settled(&f);
    assert(ABoxUfsJournal_Status(&f.store.journal)<0); /* Used, now missing: never recreate. */
    memset(&f,0,sizeof(f));boot(&f);settled(&f);
    f.disk.busy=1;begin(&f,"on1",&index);
    for (unsigned i=0;i<10;++i) tick(&f);
    ABoxClockSnapshot clock=clock_now(&f);assert(ABoxMqttIdem_TakeExecutable(&f.store.cache,index,&clock)==4003);
    f.disk.busy=0;settled(&f);f.disk.io_error=1;act(&f,index);settled(&f);
    assert(f.store.cache.failed && !ABoxMqttIdem_Response(&f.store.cache,index,NULL) && !f.disk.leased);
    ABoxMqttIdemUfs_OnModemReset(&f.store);
    assert(ABoxUfsJournal_Status(&f.store.journal)<0 && !ABoxMqttIdemUfs_Load(&f.store,f.mono));
    puts("PASS corrupt/missing media, resource contention and uncertain finalization");
}
static void recover_first_use(Fixture *f,unsigned slot)
{
    size_t index;
    unsigned writes=f->disk.writes;
    f->disk.cut_write=0;
    boot(f); settled(f);
    assert(ABoxUfsJournal_Status(&f->store.journal)==1);
    assert(f->disk.initialized==1 && f->disk.marks==1 && f->disk.writes==writes+2U);
    assert(f->disk.files[0].size==EMPTY_SIZE && f->disk.files[1].size==EMPTY_SIZE);
    /* If slot 1 is torn, recovery advances from slot 0's generation. */
    assert(f->store.journal.sequence==slot+2U);
    assert(ABoxMqttIdem_Find(&f->store.cache,"on1",digest,&index)==ABOX_IDEM_NEW);
}
static void initial_write_cuts(unsigned slot)
{
    for (size_t prefix=0;prefix<EMPTY_SIZE;++prefix) {
        Fixture f={0};
        f.disk.cut_write=slot+1U; f.disk.prefix=prefix;
        boot(&f); settled(&f);
        assert(ABoxUfsJournal_Status(&f.store.journal)==-1);
        assert(f.disk.initialized==0 && f.disk.marks==0);
        assert(f.disk.files[0].exists && f.disk.files[1].exists==(slot==1U));
        assert(f.disk.files[slot].size==prefix);
        if (slot==1U) assert(f.disk.files[0].size==EMPTY_SIZE);
        recover_first_use(&f,slot);
    }
    Fixture empty={0};
    boot(&empty); settled(&empty);
    pad_legacy(&empty.disk.files[0]); pad_legacy(&empty.disk.files[1]);
    for (size_t prefix=0;prefix<LEGACY_SIZE;++prefix) {
        Fixture cold={0};
        cold.disk.files[slot]=empty.disk.files[slot];
        cold.disk.files[slot].size=prefix;
        if (slot==1U) cold.disk.files[0]=empty.disk.files[0];
        recover_first_use(&cold,slot);
    }
    printf("PASS slot %u: %u compact and %u legacy first-use write prefixes recovered\n",
        slot,(unsigned)EMPTY_SIZE,(unsigned)LEGACY_SIZE);
}
static void reject_damaged_media(Fixture *f, unsigned existing_slots)
{
    unsigned writes=f->disk.writes, marks=f->disk.marks;
    int marker=f->disk.initialized;
    size_t index;
    for (unsigned slot=0;slot<2;++slot) {
        File *file=&f->disk.files[slot];
        file->exists=(existing_slots & (1U<<slot))!=0;
        file->size=file->exists ? EMPTY_SIZE-1U : 0;
    }
    boot(f); settled(f);
    assert(ABoxUfsJournal_Status(&f->store.journal)==-1 && !f->disk.leased);
    assert(f->disk.writes==writes && f->disk.marks==marks && f->disk.initialized==marker);
    assert(ABoxMqttIdem_Find(&f->store.cache,"on1",digest,&index)==ABOX_IDEM_UNAVAILABLE);
}
static void initialized_media_damage(void)
{
    for (unsigned existing_slots=0;existing_slots<4;++existing_slots) {
        Fixture f={0};
        boot(&f); settled(&f);
        assert(f.disk.initialized==1);
        reject_damaged_media(&f,existing_slots);
        f.disk.initialized=-1;
        reject_damaged_media(&f,existing_slots);
    }
    puts("PASS used or unknown marker with 0, 1 or 2 missing slots: no writes");
}
static void virgin_both_slots_damaged(void)
{
    Fixture f={0};
    reject_damaged_media(&f,3U);
    puts("PASS virgin marker with both slots present and torn: no writes");
}
static void reset_counts(Disk *d)
{
    d->reads=d->writes=0;
    d->write_bytes=d->read_bytes=d->read_requested=0;
}
static void compact_mirrors(const Fixture *f,size_t size)
{
    assert(size<f->store.journal.size && f->store.journal.wire_size==size);
    for (unsigned slot=0;slot<2;++slot) {
        const File *file=&f->disk.files[slot];
        assert(file->exists && file->size==size && !memcmp(file->bytes,"A4J1",4));
        assert(get32(file->bytes+4)==size && get32(file->bytes+12)==size-OVERHEAD);
        assert(get32(file->bytes+size-4U)==ABoxBootV2_Crc32(file->bytes,(uint32_t)(size-4U)));
    }
}
static void assert_save_transfers(const Fixture *f,size_t size)
{
    assert(f->disk.writes==2 && f->disk.reads==2);
    assert(f->disk.write_bytes==2U*size && f->disk.read_bytes==2U*size);
    assert(f->disk.read_requested==2U*(size+1U));
}
static void compact_phase(const Fixture *f,size_t size)
{
    compact_mirrors(f,size);
    assert_save_transfers(f,size);
}
static void compact_transfers(void)
{
    Fixture f={0};
    static const char *const ids[]={"on1","on2","on3"};
    boot_slots(&f,3); settled(&f);
    size_t size=OVERHEAD+PAYLOAD_HEADER+3U;
    for (size_t i=0;i<3;++i) {
        size_t index;
        reset_counts(&f.disk);
        begin(&f,ids[i],&index); settled(&f);
        size+=ENTRY_BYTES;
        compact_phase(&f,size);
        reset_counts(&f.disk);
        act(&f,index); settled(&f);
        size+=strlen(response);
        compact_phase(&f,size);
    }
    puts("PASS exact compact upload and EOF readback for 1, 2 and 3 records");
}
static void legacy_migration(void)
{
    Fixture f={0};
    size_t index;
    boot(&f); settled(&f);
    begin(&f,"on1",&index); settled(&f); act(&f,index); settled(&f);
    begin(&f,"on2",&index); settled(&f);
    size_t size=f.disk.files[0].size;
    uint32_t sequence=f.store.journal.sequence;
    pad_legacy(&f.disk.files[0]); pad_legacy(&f.disk.files[1]);
    reset_counts(&f.disk);
    boot(&f); settled(&f);
    compact_mirrors(&f,size);
    assert(f.store.journal.sequence==sequence+2U);
    assert(f.disk.writes==2 && f.disk.write_bytes==2U*size);
    assert(f.disk.reads==4 && f.disk.read_bytes==2U*(LEGACY_SIZE+size));
    assert(f.disk.read_requested==2U*(LEGACY_SIZE+1U)+2U*(size+1U));
    assert(ABoxMqttIdem_Find(&f.store.cache,"on1",digest,&index)==ABOX_IDEM_REPLAY);
    assert(!strcmp(ABoxMqttIdem_Response(&f.store.cache,index,NULL),response));
    assert(ABoxMqttIdem_Find(&f.store.cache,"on2",digest,&index)==ABOX_IDEM_UNCERTAIN);
    puts("PASS both legacy full-length files load and mirror compactly with reservations and responses intact");
}
static void padded_mirrors(const Fixture *f)
{
    uint8_t payload[LEGACY_SIZE];
    size_t length;
    assert(ABoxMqttIdem_Encode(&f->store.cache,payload,sizeof(payload),&length));
    assert(f->store.journal.wire_size==LEGACY_SIZE);
    for (unsigned slot=0;slot<2;++slot) {
        const File *file=&f->disk.files[slot];
        assert(file->exists && file->size==LEGACY_SIZE && !memcmp(file->bytes,"A4J1",4));
        assert(get32(file->bytes+4)==LEGACY_SIZE && get32(file->bytes+12)==length);
        assert(get32(file->bytes+LEGACY_SIZE-4U)==ABoxBootV2_Crc32(file->bytes,LEGACY_SIZE-4U));
        assert(!memcmp(file->bytes+HEADER_SIZE,payload,length));
        for (size_t i=HEADER_SIZE+length;i<LEGACY_SIZE-4U;++i) assert(!file->bytes[i]);
    }
}
static void padded_transfers(void)
{
    Fixture f={0};
    size_t index;
    init_slots(&f,DEFAULT_SLOTS);
    memset(f.workspace,0xa5,sizeof(f.workspace));
    assert(ABoxMqttIdemUfs_SetPaddedWrites(&f.store,1));
    assert(ABoxMqttIdemUfs_Load(&f.store,f.mono));
    assert(!ABoxMqttIdemUfs_SetPaddedWrites(&f.store,0));
    settled(&f);
    padded_mirrors(&f);

    reset_counts(&f.disk);
    begin(&f,"on1",&index); settled(&f);
    padded_mirrors(&f);
    assert_save_transfers(&f,LEGACY_SIZE);
    reset_counts(&f.disk);
    act(&f,index); settled(&f);
    padded_mirrors(&f);
    assert_save_transfers(&f,LEGACY_SIZE);

    reset_counts(&f.disk);
    ABoxMqttIdemUfs_OnModemReset(&f.store);
    assert(ABoxMqttIdemUfs_Load(&f.store,f.mono)); settled(&f);
    padded_mirrors(&f);
    assert(f.disk.writes==2 && f.disk.write_bytes==2U*LEGACY_SIZE && f.disk.reads==4);
    assert(f.disk.read_bytes==4U*LEGACY_SIZE && f.disk.read_requested==4U*(LEGACY_SIZE+1U));
    assert(ABoxMqttIdem_Find(&f.store.cache,"on1",digest,&index)==ABOX_IDEM_REPLAY);
    assert(!strcmp(ABoxMqttIdem_Response(&f.store.cache,index,NULL),response));

    assert(ABoxMqttIdemUfs_SetPaddedWrites(&f.store,0));
    reset_counts(&f.disk);
    begin(&f,"on2",&index); settled(&f);
    compact_phase(&f,EMPTY_SIZE+2U*ENTRY_BYTES+strlen(response));
    reset_counts(&f.disk);
    act(&f,index); settled(&f);
    compact_phase(&f,EMPTY_SIZE+2U*ENTRY_BYTES+2U*strlen(response));
    puts("PASS legacy-compatible padded writes and Load repairs, compact saves after mode switch");
}
static void malformed_load(void)
{
    enum { SMALL_LENGTH, LARGE_LENGTH, PREFIX, TRAILING, MISPLACED_CRC };
    for (unsigned fault=SMALL_LENGTH;fault<=MISPLACED_CRC;++fault) {
        Fixture f={0};
        boot(&f); settled(&f);
        File *file=&f.disk.files[0];
        switch (fault) {
        case SMALL_LENGTH:
            --file->size; seal(file); /* Real EOF and CRC with a payload that cannot fit. */
            break;
        case LARGE_LENGTH:
            file->size=LEGACY_SIZE+1U; seal(file);
            break;
        case PREFIX:
            --file->size;
            break;
        case TRAILING:
            ++file->size;
            break;
        case MISPLACED_CRC:
            file->bytes[file->size-4U]^=1U;
            put32(file->bytes+file->size-3U,ABoxBootV2_Crc32(file->bytes,(uint32_t)(file->size-4U)));
            break;
        }
        f.disk.files[1]=*file;
        reset_counts(&f.disk);
        boot(&f); settled(&f);
        assert(ABoxUfsJournal_Status(&f.store.journal)==-1 && !f.disk.leased);
        assert(f.disk.writes==0 && f.disk.marks==1);
    }
    puts("PASS invalid wire size, truncated prefix, trailing byte and misplaced CRC fail closed");
}
static void corrupted_verify(void)
{
    for (unsigned trailing=0;trailing<=1;++trailing) {
        Fixture f={0};
        size_t index;
        boot(&f); settled(&f);
        reset_counts(&f.disk);
        begin(&f,"on1",&index);
        for (unsigned i=0;i<20 && !f.disk.writes;++i) tick(&f);
        assert(f.disk.writes==1 && !f.disk.reads && f.disk.leased);
        File *file=&f.disk.files[f.store.journal.slot];
        if (trailing) ++file->size;
        else {
            file->bytes[HEADER_SIZE]^=1U;
            seal(file); /* A valid CRC for the wrong payload still fails verification. */
        }
        settled(&f);
        ABoxClockSnapshot clock=clock_now(&f);
        assert(ABoxUfsJournal_Status(&f.store.journal)==-1 && !f.disk.leased);
        assert(f.disk.writes==1 && f.disk.reads==1 && f.disk.marks==1);
        assert(ABoxMqttIdem_TakeExecutable(&f.store.cache,index,&clock)==4003);
    }
    puts("PASS failed verification blocks the second write and dispatch");
}
static void expiry_cleanup(void)
{
    Fixture f={0};
    size_t first,old_final,old_reserved,boundary,prepared,dispatched,mono_protected,index;
    boot_slots(&f,MAX_SLOTS); settled(&f);
    begin(&f,"first",&first); settled(&f); act(&f,first); settled(&f);
    begin(&f,"old-final",&old_final); settled(&f); act(&f,old_final); settled(&f);
    begin(&f,"old-reserved",&old_reserved); settled(&f);
    f.mono+=1000U;
    begin(&f,"utc-boundary",&boundary); settled(&f); act(&f,boundary); settled(&f);
    boot_slots(&f,MAX_SLOTS); settled(&f);
    assert(f.entries[old_reserved].state==ABOX_IDEM_INTERRUPTED);

    begin_for(&f,"prepared",&prepared,100U); settled(&f);
    begin_for(&f,"dispatched",&dispatched,100U); settled(&f);
    ABoxClockSnapshot clock=clock_now(&f);
    assert(ABoxMqttIdem_TakeExecutable(&f.store.cache,dispatched,&clock)==200);
    begin_for(&f,"mono-protected",&mono_protected,100U); settled(&f);
    act(&f,mono_protected); settled(&f);

    uint64_t lower=ABoxMqttV4_IdempotencyProtectUntil(f.entries[boundary].expires_at);
    f.mono=clock.mono_ms=f.entries[dispatched].protect_mono;
    clock.utc_ms=lower+clock.error_ms;
    assert(lower>ABoxMqttV4_IdempotencyProtectUntil(f.entries[mono_protected].expires_at));
    assert(clock.mono_ms<f.entries[mono_protected].protect_mono);
    assert(lower>ABoxMqttV4_IdempotencyProtectUntil(f.entries[prepared].expires_at));
    assert(clock.mono_ms>=f.entries[prepared].protect_mono);
    assert(lower>ABoxMqttV4_IdempotencyProtectUntil(f.entries[dispatched].expires_at));

    uint64_t expires=clock.utc_ms+5000U;
    uint8_t changed[32]={8};
    assert(ABoxMqttIdem_Begin(&f.store.cache,"first",digest,expires,&clock,&index)==4003);
    assert(ABoxMqttIdem_Begin(&f.store.cache,"first",changed,expires,&clock,&index)==4006);
    assert(ABoxMqttIdem_Begin(&f.store.cache,"new",digest,expires,&clock,&index)==200 && index==first);
    assert(f.entries[old_final].state==ABOX_IDEM_EMPTY && f.entries[old_reserved].state==ABOX_IDEM_EMPTY);
    assert(f.entries[boundary].state==ABOX_IDEM_FINAL && f.entries[mono_protected].state==ABOX_IDEM_FINAL);
    assert(f.entries[prepared].state==ABOX_IDEM_PREPARED && f.entries[dispatched].state==ABOX_IDEM_DISPATCHED);
    settled(&f);

    boot_slots(&f,MAX_SLOTS); settled(&f);
    assert(ABoxMqttIdem_Find(&f.store.cache,"first",digest,&index)==ABOX_IDEM_NEW);
    assert(ABoxMqttIdem_Find(&f.store.cache,"old-final",digest,&index)==ABOX_IDEM_NEW);
    assert(ABoxMqttIdem_Find(&f.store.cache,"old-reserved",digest,&index)==ABOX_IDEM_NEW);
    assert(ABoxMqttIdem_Find(&f.store.cache,"utc-boundary",digest,&index)==ABOX_IDEM_REPLAY);
    assert(!strcmp(ABoxMqttIdem_Response(&f.store.cache,index,NULL),response));
    assert(ABoxMqttIdem_Find(&f.store.cache,"mono-protected",digest,&index)==ABOX_IDEM_REPLAY);
    assert(!strcmp(ABoxMqttIdem_Response(&f.store.cache,index,NULL),response));
    assert(ABoxMqttIdem_Find(&f.store.cache,"prepared",digest,&index)==ABOX_IDEM_UNCERTAIN);
    assert(ABoxMqttIdem_Find(&f.store.cache,"dispatched",digest,&index)==ABOX_IDEM_UNCERTAIN);
    assert(ABoxMqttIdem_Find(&f.store.cache,"new",digest,&index)==ABOX_IDEM_UNCERTAIN);
    puts("PASS pruning all expired final/interrupted slots preserves protection, active reservations and first-slot reuse");
}
static void transfer_reset(void)
{
    for (unsigned timeout=0;timeout<=1;++timeout) {
        Fixture f={0};
        size_t index;
        boot(&f); settled(&f);
        ABoxUfsJournal *journal=&f.store.journal;
        begin(&f,"on1",&index);
        tick(&f); tick(&f);
        assert(journal->wire_size==EMPTY_SIZE+ENTRY_BYTES && journal->submitted && f.disk.pending);
        if (timeout) {
            f.mono+=60000U; tick(&f);
            assert(!f.disk.pending && !journal->wire_size && !journal->leased);
            assert(ABoxUfsJournal_Status(journal)==-1);
        } else f.disk.pending=0; /* A physical reset aborts the modem operation. */
        ABoxMqttIdemUfs_OnModemReset(&f.store);
        assert(!journal->wire_size && !journal->expected_crc && !journal->submitted && !journal->leased);
        assert(!journal->sequence && !journal->copies && !journal->found && !journal->absent);
        if (timeout) assert(!ABoxMqttIdemUfs_Load(&f.store,f.mono) && ABoxUfsJournal_Status(journal)==-1);
        else {
            assert(ABoxMqttIdemUfs_Load(&f.store,f.mono) && !journal->wire_size);
            settled(&f);
            compact_mirrors(&f,EMPTY_SIZE);
            assert(ABoxMqttIdem_Find(&f.store.cache,"on1",digest,&index)==ABOX_IDEM_NEW);
        }
    }
    puts("PASS timeout cancels the operation and reset reloads only recoverable transactions");
}
int main(int argc, char **argv)
{
    if (argc==1) { basic(); cuts(); legacy_cuts(); failures(); }
    else if (argc!=2) return 2;
    else if (!strcmp(argv[1],"first_slot0_cut")) initial_write_cuts(0);
    else if (!strcmp(argv[1],"first_slot1_cut")) initial_write_cuts(1);
    else if (!strcmp(argv[1],"initialized_media_damage")) initialized_media_damage();
    else if (!strcmp(argv[1],"virgin_both_slots_damaged")) virgin_both_slots_damaged();
    else if (!strcmp(argv[1],"compact_transfers")) compact_transfers();
    else if (!strcmp(argv[1],"legacy_migration")) legacy_migration();
    else if (!strcmp(argv[1],"padded_transfers")) padded_transfers();
    else if (!strcmp(argv[1],"malformed_wire")) { malformed_load(); corrupted_verify(); }
    else if (!strcmp(argv[1],"expiry_cleanup")) expiry_cleanup();
    else if (!strcmp(argv[1],"transfer_reset")) transfer_reset();
    else return 2;
    return 0;
}

// Simple logging that allows concurrent FS system calls.
//
// A log transaction contains the updates of multiple FS system
// calls. The logging system only commits when there are
// no FS system calls active. Thus there is never
// any reasoning required about whether a commit might
// write an uncommitted system call's updates to disk.
//
// A system call should call begin_op()/end_op() to mark
// its start and end. Usually begin_op() just increments
// the count of in-progress FS system calls and returns.
// But if it thinks the log is close to running out, it
// sleeps until the last outstanding end_op() commits.
//
// The log is a physical re-do log containing disk blocks.
// The on-disk log format:
//   header block, containing block #s for block A, B, C, ...
//   block A
//   block B
//   block C
//   ...
// Log appends are synchronous.

// Contents of the header block, used for both the on-disk header block
// and to keep track in memory of logged block# before commit.
#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "buf.h"
#include "slab.h"

struct logheader {
  int n;
#if MY_ALLOCATOR
  int *block;
#else
  int block[LOGBLOCKS];
#endif
};

struct log {
  struct spinlock lock;
  int start;
  int outstanding;
  int committing;
  int dev;
#if MY_ALLOCATOR
  struct logheader *lh;
#else
  struct logheader lh;
#endif
};
struct log log;

static void recover_from_log(void);
static void commit();

void
initlog(int dev, struct superblock *sb)
{
  if (sizeof(struct logheader) >= BSIZE)
    panic("initlog: too big logheader");

  initlock(&log.lock, "log");

#if MY_ALLOCATOR
  log.lh = (struct logheader*)slab_kmalloc(sizeof(struct logheader));
  if(log.lh == 0)
    panic("initlog: slab_kmalloc lh");
  log.lh->block = (int*)slab_kmalloc(sizeof(int) * LOGBLOCKS);
  if(log.lh->block == 0)
    panic("initlog: slab_kmalloc lh->block");
#endif

  log.start = sb->logstart;
  log.dev = dev;
  recover_from_log();
}

static void
install_trans(int recovering)
{
  int tail;
#if MY_ALLOCATOR
  int n = log.lh->n;
#else
  int n = log.lh.n;
#endif

  for (tail = 0; tail < n; tail++) {
    if(recovering) {
#if MY_ALLOCATOR
      printf("recovering tail %d dst %d\n", tail, log.lh->block[tail]);
#else
      printf("recovering tail %d dst %d\n", tail, log.lh.block[tail]);
#endif
    }
#if MY_ALLOCATOR
    struct buf *lbuf = bread(log.dev, log.start+tail+1);
    struct buf *dbuf = bread(log.dev, log.lh->block[tail]);
#else
    struct buf *lbuf = bread(log.dev, log.start+tail+1);
    struct buf *dbuf = bread(log.dev, log.lh.block[tail]);
#endif
    memmove(dbuf->data, lbuf->data, BSIZE);
    bwrite(dbuf);
    if(recovering == 0)
      bunpin(dbuf);
    brelse(lbuf);
    brelse(dbuf);
  }
}

// Read the log header from disk into the in-memory log header
static void
read_head(void)
{
  struct buf *buf = bread(log.dev, log.start);

  // Na disku je uvek struktura sa NIZOM, bez obzira na MY_ALLOCATOR
  struct {
    int n;
    int block[LOGBLOCKS];
  } *lh = (void*)(buf->data);

  int i;
#if MY_ALLOCATOR
  log.lh->n = lh->n;
  for (i = 0; i < log.lh->n; i++) {
    log.lh->block[i] = lh->block[i];
  }
#else
  log.lh.n = lh->n;
  for (i = 0; i < log.lh.n; i++) {
    log.lh.block[i] = lh->block[i];
  }
#endif
  brelse(buf);
}

// Write in-memory log header to disk.
static void
write_head(void)
{
  struct buf *buf = bread(log.dev, log.start);

  // Na disku mora da se upise struktura sa NIZOM
  struct {
    int n;
    int block[LOGBLOCKS];
  } *hb = (void*)(buf->data);

  int i;
#if MY_ALLOCATOR
  hb->n = log.lh->n;
  for (i = 0; i < log.lh->n; i++) {
    hb->block[i] = log.lh->block[i];
  }
#else
  hb->n = log.lh.n;
  for (i = 0; i < log.lh.n; i++) {
    hb->block[i] = log.lh.block[i];
  }
#endif
  bwrite(buf);
  brelse(buf);
}

static void
recover_from_log(void)
{
  read_head();
  install_trans(1);
#if MY_ALLOCATOR
  log.lh->n = 0;
#else
  log.lh.n = 0;
#endif
  write_head();
}

void
begin_op(void)
{
  acquire(&log.lock);
  while(1){
#if MY_ALLOCATOR
    int n = log.lh->n;
#else
    int n = log.lh.n;
#endif
    if(log.committing){
      sleep(&log, &log.lock);
    } else if(n + (log.outstanding+1)*MAXOPBLOCKS > LOGBLOCKS){
      sleep(&log, &log.lock);
    } else {
      log.outstanding += 1;
      release(&log.lock);
      break;
    }
  }
}

void
end_op(void)
{
  int do_commit = 0;
  acquire(&log.lock);
  log.outstanding -= 1;
  if(log.committing)
    panic("log.committing");
  if(log.outstanding == 0){
    do_commit = 1;
    log.committing = 1;
  } else {
    wakeup(&log);
  }
  release(&log.lock);

  if(do_commit){
    commit();
    acquire(&log.lock);
    log.committing = 0;
    wakeup(&log);
    release(&log.lock);
  }
}

static void
write_log(void)
{
  int tail;
#if MY_ALLOCATOR
  int n = log.lh->n;
#else
  int n = log.lh.n;
#endif

  for (tail = 0; tail < n; tail++) {
    struct buf *to = bread(log.dev, log.start+tail+1);
#if MY_ALLOCATOR
    struct buf *from = bread(log.dev, log.lh->block[tail]);
#else
    struct buf *from = bread(log.dev, log.lh.block[tail]);
#endif
    memmove(to->data, from->data, BSIZE);
    bwrite(to);
    brelse(from);
    brelse(to);
  }
}

static void
commit()
{
#if MY_ALLOCATOR
  int n = log.lh->n;
#else
  int n = log.lh.n;
#endif

  if (n > 0) {
    write_log();
    write_head();
    install_trans(0);
#if MY_ALLOCATOR
    log.lh->n = 0;
#else
    log.lh.n = 0;
#endif
    write_head();
  }
}

void
log_write(struct buf *b)
{
  int i;
  acquire(&log.lock);
#if MY_ALLOCATOR
  int n = log.lh->n;
#else
  int n = log.lh.n;
#endif

  if (n >= LOGBLOCKS)
    panic("too big a transaction");
  if (log.outstanding < 1)
    panic("log_write outside of trans");

  for (i = 0; i < n; i++) {
#if MY_ALLOCATOR
    if (log.lh->block[i] == b->blockno)
#else
    if (log.lh.block[i] == b->blockno)
#endif
      break;
  }
#if MY_ALLOCATOR
  log.lh->block[i] = b->blockno;
  if (i == n) {
    bpin(b);
    log.lh->n++;
  }
#else
  log.lh.block[i] = b->blockno;
  if (i == n) {
    bpin(b);
    log.lh.n++;
  }
#endif
  release(&log.lock);
}
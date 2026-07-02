use std::sync::Mutex;
use std::time::{SystemTime, UNIX_EPOCH};

// 雪花算法 ID 生成器（仅业务模块按需使用，基座模块用 PG 自增）
// 64bit: 1(符号) + 41(时间戳) + 5(数据中心) + 5(机器) + 12(序列号)

const EPOCH: u64 = 1658102400000; // 2022-07-18 00:00:00 UTC
const WORKER_BITS: u64 = 5;
const DATACENTER_BITS: u64 = 5;
const SEQUENCE_BITS: u64 = 12;
const MAX_SEQUENCE: u64 = (1 << SEQUENCE_BITS) - 1;

pub struct SnowFlake {
  worker_id: u64,
  datacenter_id: u64,
  sequence: u64,
  last_timestamp: u64,
}

impl SnowFlake {
  pub fn new(worker_id: u64, datacenter_id: u64) -> Self {
    assert!(worker_id < (1 << WORKER_BITS), "worker_id 超出范围");
    assert!(
      datacenter_id < (1 << DATACENTER_BITS),
      "datacenter_id 超出范围"
    );
    Self {
      worker_id,
      datacenter_id,
      sequence: 0,
      last_timestamp: 0,
    }
  }

  pub fn next_id(&mut self) -> i64 {
    let mut timestamp = Self::current_millis();

    if timestamp == self.last_timestamp {
      self.sequence = (self.sequence + 1) & MAX_SEQUENCE;
      if self.sequence == 0 {
        while timestamp <= self.last_timestamp {
          timestamp = Self::current_millis();
        }
      }
    } else {
      self.sequence = 0;
    }

    self.last_timestamp = timestamp;

    let id = ((timestamp - EPOCH) << (WORKER_BITS + DATACENTER_BITS + SEQUENCE_BITS))
      | (self.datacenter_id << (WORKER_BITS + SEQUENCE_BITS))
      | (self.worker_id << SEQUENCE_BITS)
      | self.sequence;

    id as i64
  }

  fn current_millis() -> u64 {
    SystemTime::now()
      .duration_since(UNIX_EPOCH)
      .expect("时钟回拨")
      .as_millis() as u64
  }
}

// 全局单例（线程安全）
pub fn create_id_gen(worker_id: u64, datacenter_id: u64) -> Mutex<SnowFlake> {
  Mutex::new(SnowFlake::new(worker_id, datacenter_id))
}

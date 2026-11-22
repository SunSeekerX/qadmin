<template>
  <div class="app-container" v-loading="pageLoading">
    <el-row>
      <el-col :span="24" class="card-box max-w-[1248px]">
        <el-card>
          <template #header
            ><Monitor style="width: 1em; height: 1em; vertical-align: middle" />
            <span style="vertical-align: middle">基本信息</span></template
          >
          <div class="overflow-x-auto">
            <dl class="m-0 grid min-w-[960px] grid-cols-[repeat(4,minmax(100px,1fr)_minmax(140px,1fr))]">
              <dt class="m-0 p-2"><div class="cell">Redis版本</div></dt><dd class="m-0 p-2"><div class="cell" v-if="cache.info">{{ cache.info.redis_version }}</div></dd>
              <dt class="m-0 p-2"><div class="cell">运行模式</div></dt><dd class="m-0 p-2"><div class="cell" v-if="cache.info">{{
                      cache.info.redis_mode == 'standalone' ? '单机' : '集群'
                    }}</div></dd>
              <dt class="m-0 p-2"><div class="cell">端口</div></dt><dd class="m-0 p-2"><div class="cell" v-if="cache.info">{{ cache.info.tcp_port }}</div></dd>
              <dt class="m-0 p-2"><div class="cell">客户端数</div></dt><dd class="m-0 p-2"><div class="cell" v-if="cache.info">{{ cache.info.connected_clients }}</div></dd>
              <dt class="m-0 p-2"><div class="cell">运行时间(天)</div></dt><dd class="m-0 p-2"><div class="cell" v-if="cache.info">{{ cache.info.uptime_in_days }}</div></dd>
              <dt class="m-0 p-2"><div class="cell">使用内存</div></dt><dd class="m-0 p-2"><div class="cell" v-if="cache.info">{{ cache.info.used_memory_human }}</div></dd>
              <dt class="m-0 p-2"><div class="cell">使用CPU</div></dt><dd class="m-0 p-2"><div class="cell" v-if="cache.info">{{
                      parseFloat(cache.info.used_cpu_user_children).toFixed(2)
                    }}</div></dd>
              <dt class="m-0 p-2"><div class="cell">内存配置</div></dt><dd class="m-0 p-2"><div class="cell" v-if="cache.info">{{ cache.info.maxmemory_human }}</div></dd>
              <dt class="m-0 p-2"><div class="cell">AOF是否开启</div></dt><dd class="m-0 p-2"><div class="cell" v-if="cache.info">{{ cache.info.aof_enabled == '0' ? '否' : '是' }}</div></dd>
              <dt class="m-0 p-2"><div class="cell">RDB是否成功</div></dt><dd class="m-0 p-2"><div class="cell" v-if="cache.info">{{ cache.info.rdb_last_bgsave_status }}</div></dd>
              <dt class="m-0 p-2"><div class="cell">Key数量</div></dt><dd class="m-0 p-2"><div class="cell" v-if="cache.dbSize">{{ cache.dbSize }} </div></dd>
              <dt class="m-0 p-2"><div class="cell">网络入口/出口</div></dt><dd class="m-0 p-2"><div class="cell" v-if="cache.info"
                      >{{ cache.info.instantaneous_input_kbps }}kps/{{ cache.info.instantaneous_output_kbps }}kps</div
                    ></dd>
            </dl>
          </div>
        </el-card>
      </el-col>

      <el-col :span="12" :xs="24" class="card-box">
        <el-card>
          <template #header
            ><PieChart style="width: 1em; height: 1em; vertical-align: middle" />
            <span style="vertical-align: middle">命令统计</span></template
          >
          <div class="el-table el-table--enable-row-hover el-table--medium">
            <div ref="commandstats" style="height: 420px" />
          </div>
        </el-card>
      </el-col>

      <el-col :span="12" :xs="24" class="card-box">
        <el-card>
          <template #header
            ><Odometer style="width: 1em; height: 1em; vertical-align: middle" />
            <span style="vertical-align: middle">内存信息</span></template
          >
          <div class="el-table el-table--enable-row-hover el-table--medium">
            <div ref="usedmemory" style="height: 420px" />
          </div>
        </el-card>
      </el-col>
    </el-row>
  </div>
</template>

<script setup name="Cache">
import * as echarts from 'echarts'

import { getCache } from '@/admin/libs/http_api.js'

const cache = ref([])
const commandstats = ref(null)
const usedmemory = ref(null)
const pageLoading = ref(false)

const getList = async () => {
  pageLoading.value = true
  const response = await getCache()
  pageLoading.value = false
  if (!response) return
  cache.value = response.data

  const commandstatsIntance = echarts.init(commandstats.value, 'macarons')
  commandstatsIntance.setOption({
    tooltip: {
      trigger: 'item',
      formatter: '{a} <br/>{b} : {c} ({d}%)',
    },
    series: [
      {
        name: '命令',
        type: 'pie',
        roseType: 'radius',
        radius: [15, 95],
        center: ['50%', '38%'],
        data: response.data.commandStats,
        animationEasing: 'cubicInOut',
        animationDuration: 1000,
      },
    ],
  })

  const usedmemoryInstance = echarts.init(usedmemory.value, 'macarons')
  usedmemoryInstance.setOption({
    tooltip: {
      formatter: '{b} <br/>{a} : ' + cache.value.info.used_memory_human,
    },
    series: [
      {
        name: '峰值',
        type: 'gauge',
        min: 0,
        max: 1000,
        detail: {
          formatter: cache.value.info.used_memory_human,
        },
        data: [
          {
            value: parseFloat(cache.value.info.used_memory_human),
            name: '内存消耗',
          },
        ],
      },
    ],
  })
}

getList()
</script>

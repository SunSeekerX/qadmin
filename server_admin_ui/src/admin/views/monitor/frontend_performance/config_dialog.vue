<template>
  <el-dialog
    v-model="visible"
    title="前端监控设置"
    width="min(780px, calc(100vw - 24px))"
    align-center
    append-to-body
    :close-on-click-modal="false"
    :close-on-press-escape="!saving"
    :show-close="!saving"
    :before-close="beforeClose"
    destroy-on-close
    @open="load"
  >
    <div v-loading="loading" class="flex flex-col gap-3">
      <el-alert v-if="error" :title="error" type="error" :closable="false" show-icon />
      <div v-if="!form && !loading">
        <el-button icon="Refresh" @click="load">重新读取</el-button>
      </div>
      <el-form
        v-if="form"
        v-config-diff="configDiff" :inert="saving"
        :model="form"
        :disabled="saving || loading"
        label-position="top"
        class="admin-form-grid"
      >
        <el-form-item label="接收性能数据" data-config-key="enabled">
          <el-switch v-model="form.enabled" active-text="开启" inactive-text="暂停" />
        </el-form-item>

        <el-form-item label="性能告警" data-config-key="alerts.enabled">
          <el-switch v-model="form.alerts.enabled" active-text="开启告警记录" inactive-text="关闭" />
        </el-form-item>

        <div class="admin-form-span-2 flex flex-col gap-2 mb-2">
          <div class="flex flex-wrap items-center justify-between gap-2">
            <span class="font-semibold text-[var(--el-text-color-primary)]">项目与来源 ({{ form.projects.length }} / 32)</span>
            <el-button icon="Plus" :disabled="form.projects.length >= 32" @click="addProject">添加项目</el-button>
          </div>
          <div
            v-for="(project, index) in form.projects"
            :key="index"
            class="rounded-lg border border-solid border-[var(--el-border-color-lighter)] bg-[var(--el-fill-color-lighter)] p-3 flex flex-col gap-2"
          >
            <div class="flex flex-wrap items-center gap-2">
              <el-input v-model="project.name" class="!field-w-44" placeholder="项目名称" aria-label="项目名称" />
              <el-input v-model="project.id" class="!field-w-44" placeholder="SDK 项目标识" aria-label="SDK 项目标识" />
              <el-switch v-model="project.enabled" active-text="接收" inactive-text="暂停" />
              <el-popconfirm title="移除后该项目的新事件将不再接收，历史数据仍保留。确认移除？" width="300" @confirm="removeProject(index)">
                <template #reference>
                  <el-button type="danger" plain icon="Delete" class="ml-auto">移除</el-button>
                </template>
              </el-popconfirm>
            </div>
            <el-input
              v-model="project.originsText"
              type="textarea"
              :rows="3"
              placeholder="每行一个 Origin，例如 https://example.com&#10;留空只允许接收端同源页面"
              aria-label="允许上报的来源"
            />
          </div>
        </div>

        <el-form-item label="触发条件" class="admin-form-span-2">
          <div class="flex flex-wrap items-center gap-2">
            <span>每窗口至少</span>
            <el-input-number v-model="form.alerts.minSamples" data-config-key="alerts.minSamples" :min="2" :max="100000" :precision="0" class="!field-w-28" aria-label="最低样本数" />
            <span>条，每</span>
            <el-input-number v-model="form.alerts.windowMinutes" data-config-key="alerts.windowMinutes" :min="5" :max="60" :precision="0" class="!field-w-24" aria-label="窗口分钟数" />
            <span>分钟，连续</span>
            <el-input-number v-model="form.alerts.consecutiveWindows" data-config-key="alerts.consecutiveWindows" :min="2" :max="4" :precision="0" class="!field-w-24" aria-label="连续窗口数" />
            <span>个完整窗口超标</span>
          </div>
        </el-form-item>

        <el-form-item v-for="metric in perfModel.thresholdMetrics" :key="metric.value" :label="metric.label" :data-config-key="`alerts.thresholds.${metric.value}`">
          <div class="flex flex-wrap items-center gap-2">
            <el-checkbox :model-value="form.alerts.thresholds[metric.value] != null" @change="toggleThreshold(metric.value, $event)">启用</el-checkbox>
            <el-input-number
              v-model="form.alerts.thresholds[metric.value]"
              :disabled="form.alerts.thresholds[metric.value] == null"
              :min="metric.value === 'CLS' ? 0.00001 : 0.01"
              :precision="metric.value === 'CLS' ? 5 : 2"
              :step="metric.value === 'CLS' ? 0.05 : 100"
              class="!field-w-36"
            />
            <span class="text-[var(--el-text-color-secondary)]">{{ metric.unit || '无单位' }}</span>
          </div>
        </el-form-item>
      </el-form>
    </div>
    <template #footer>
      <div class="dialog-footer">
        <el-button :disabled="saving" @click="close">取消</el-button>
        <el-button :disabled="!form || loading" :loading="saving" @click="save(false)">保存</el-button>
        <el-button type="primary" :disabled="!form || loading" :loading="saving" @click="save(true)">保存并关闭</el-button>
      </div>
    </template>
  </el-dialog>
</template>

<script setup>
import { ref } from 'vue'
import { ElMessage } from 'element-plus'

import { useConfigDiff } from '@/admin/libs/config_diff.js'
import { getFrontendConfig, saveFrontendConfig } from './http_api.js'
import * as perfModel from './model.js'

const defaultPerfConfig = () => ({
  enabled: true,
  alerts: {
    enabled: true,
    minSamples: 20,
    windowMinutes: 15,
    consecutiveWindows: 2,
    thresholds: { ...perfModel.defaultThresholds },
  },
})

const visible = defineModel({ type: Boolean })
const emit = defineEmits(['saved'])
const form = ref(null)
const configDiff = useConfigDiff(form, defaultPerfConfig, {
  enabled: () => Boolean(visible.value && form.value),
  ignore: ['projects'],
})
const loading = ref(false)
const saving = ref(false)
const error = ref('')
let loadVersion = 0

const load = async () => {
  const version = ++loadVersion
  form.value = null
  error.value = ''
  loading.value = true
  const response = await getFrontendConfig()
  if (version !== loadVersion) return
  loading.value = false
  if (response?.code !== 200 || !response.data) { error.value = '配置读取失败，请重试'; return }
  form.value = perfModel.configDraft(response.data)
}

const addProject = () => form.value.projects.push({ id: '', name: '', enabled: true, originsText: '' })
const removeProject = (index) => form.value.projects.splice(index, 1)
const toggleThreshold = (metric, enabled) => {
  if (enabled) form.value.alerts.thresholds[metric] = perfModel.defaultThresholds[metric]
  else delete form.value.alerts.thresholds[metric]
}
const close = () => { if (!saving.value) { loadVersion++; visible.value = false } }
const beforeClose = (done) => { if (!saving.value) { loadVersion++; done() } }

const save = async (closeAfter) => {
  if (saving.value || !form.value) return
  const payload = perfModel.configPayload(form.value)
  error.value = perfModel.validateConfig(payload)
  if (error.value) return
  saving.value = true
  const response = await saveFrontendConfig(payload)
  saving.value = false
  if (response?.code !== 200 || !response.data) { error.value = response?.msg || '保存失败，输入已保留'; return }
  form.value = perfModel.configDraft(response.data)
  error.value = ''
  emit('saved', response.data)
  ElMessage.success('前端监控设置已保存')
  configDiff.markSaved()
  if (closeAfter) visible.value = false
}
</script>

<template>
  <el-dialog
    :title="title"
    :model-value="modelValue"
    width="min(480px, calc(100vw - 24px))"
    align-center
    append-to-body
    :close-on-click-modal="false"
    :close-on-press-escape="!isUploading"
    :show-close="!isUploading"
    @update:model-value="emit('update:modelValue', $event)"
  >
    <el-upload
      ref="uploadRef"
      :limit="1"
      accept=".xlsx, .xls"
      :headers="headers"
      :action="uploadImportUrl + '?updateSupport=' + updateSupport"
      :disabled="isUploading"
      :on-progress="handleFileUploadProgress"
      :on-success="handleFileSuccess"
      :auto-upload="false"
      drag
    >
      <el-icon class="el-icon--upload"><upload-filled /></el-icon>
      <div class="el-upload__text">将文件拖到此处，或<em>点击上传</em></div>
      <template #tip>
        <div class="mt-3 flex flex-col items-center gap-2 text-center">
          <el-checkbox v-model="updateSupport" :true-value="1" :false-value="0">是否更新已经存在的用户数据</el-checkbox>
          <div class="flex flex-wrap items-center justify-center gap-2 text-[var(--el-text-color-secondary)]">
            <span>仅允许导入 xls、xlsx 格式文件</span>
            <el-button type="primary" plain :loading="templateLoading" @click="importTemplate">下载模板</el-button>
          </div>
        </div>
      </template>
    </el-upload>
    <template #footer>
      <div class="dialog-footer">
        <el-button type="primary" :loading="isUploading" @click="submitFileForm">确 定</el-button>
        <el-button :disabled="isUploading" @click="emit('update:modelValue', false)">取 消</el-button>
      </div>
    </template>
  </el-dialog>
</template>

<script setup>
import { computed, getCurrentInstance, ref } from 'vue'

import { getToken } from '@/admin/libs/auth.js'
import { getBaseApi } from '@/shared/libs/backend_config.js'

defineProps({
  modelValue: { type: Boolean, default: false },
  title: { type: String, default: '用户导入' },
})

const emit = defineEmits(['update:modelValue', 'imported'])

const { proxy } = getCurrentInstance()
const uploadRef = ref(null)
const isUploading = ref(false)
const updateSupport = ref(0)
const templateLoading = ref(false)
const headers = computed(() => ({ Authorization: 'Bearer ' + getToken() }))
const uploadImportUrl = computed(() => getBaseApi() + '/system/user/importData')

const importTemplate = () => {
  templateLoading.value = true
  proxy.download('system/user/importTemplate', {}, `user_template_${new Date().getTime()}.xlsx`).finally(() => {
    templateLoading.value = false
  })
}

const handleFileUploadProgress = () => {
  isUploading.value = true
}

const handleFileSuccess = (response, file) => {
  emit('update:modelValue', false)
  isUploading.value = false
  uploadRef.value?.handleRemove(file)
  proxy.$alert(
    "<div style='overflow: auto;overflow-x: hidden;max-height: 70vh;padding: 10px 20px 0;'>" + response.msg + '</div>',
    '导入结果',
    { dangerouslyUseHTMLString: true },
  )
  emit('imported')
}

const submitFileForm = () => {
  uploadRef.value?.submit()
}
</script>

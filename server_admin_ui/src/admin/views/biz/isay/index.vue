<template>
  <div class="app-container">
    <div class="flex items-center justify-between mb-4">
      <span class="text-lg font-medium">随言</span>
      <el-button v-if="hasPermiOr(['biz:isay:add'])" type="primary" @click="handleAdd">发布新随言</el-button>
    </div>

    <pagination
      v-show="total > 0"
      :total="total"
      v-model:page="queryParams.pageNum"
      v-model:limit="queryParams.pageSize"
      storage-key="biz:isay"
      @pagination="getList"
    />

    <div v-loading="loading" class="isay-timeline">
      <div v-if="!list.length && !loading" class="text-center py-16 text-gray-400 text-sm">
        还没有随言，点击上方按钮发布第一条
      </div>
      <div v-for="item in list" :key="item.id" class="isay-item mb-6">
        <div class="isay-card">
          <div class="isay-meta flex items-center justify-between mb-3">
            <div class="flex items-center gap-3">
              <span class="text-sm text-gray-400">{{ formatDateTimeShort(item.createTime) }}</span>
              <span v-if="item.status === '1'" class="text-sm text-orange-400">[隐藏]</span>
            </div>
            <div class="isay-actions flex gap-1">
              <el-button v-if="hasPermiOr(['biz:isay:edit'])" type="primary" @click="handleEdit(item)">编辑</el-button>
              <el-popconfirm v-if="hasPermiOr(['biz:isay:remove'])" title="确认删除这条随言？" width="220" @confirm="handleDelete(item)">
                <template #reference>
                  <el-button type="danger">删除</el-button>
                </template>
              </el-popconfirm>
            </div>
          </div>
          <div class="isay-content markdown-body" v-html="renderMarkdown(item.content)"></div>
        </div>
      </div>
    </div>


    <el-dialog :title="dialogTitle" v-model="dialogVisible" :width="isMobile ? '95%' : '700px'" append-to-body :close-on-click-modal="false">
      <el-form ref="formRef" :model="form" :rules="rules" label-width="60px">
        <el-form-item label="内容" prop="content">
          <el-input v-model="form.content" type="textarea" :rows="10" placeholder="支持 Markdown 格式" />
        </el-form-item>
        <el-form-item label="状态">
          <el-radio-group v-model="form.status">
            <el-radio value="0">发布</el-radio>
            <el-radio value="1">隐藏</el-radio>
          </el-radio-group>
        </el-form-item>
        <el-form-item v-if="form.content" label="预览">
          <div class="markdown-body w-full p-4 border border-[var(--el-border-color-lighter)] rounded min-h-[60px]" v-html="renderMarkdown(form.content)"></div>
        </el-form-item>
      </el-form>
      <template #footer>
        <el-button @click="dialogVisible = false">取消</el-button>
        <el-button type="primary" plain @click="submitForm(false)">保存</el-button>
        <el-button type="primary" @click="submitForm(true)">保存并且关闭</el-button>
      </template>
    </el-dialog>
  </div>
</template>

<script setup name="BizIsay">
import { marked } from 'marked'
import DOMPurify from 'dompurify'

import { hasPermiOr } from '@/admin/libs/permission.js'
import * as modal from '@/admin/libs/modal.js'
import * as pagePref from '@/admin/libs/page_pref.js'
import useAppStore from '@/admin/store/modules/app.js'
import { formatDateTimeShort } from '@/shared/libs/lib.js'
import * as httpApis from './http_api.js'

const renderMarkdown = (md) => DOMPurify.sanitize(marked.parse(md || ''))

const isMobile = computed(() => useAppStore().device === 'mobile')

const formRef = ref(null)
const list = ref([])
const loading = ref(false)
const initialized = ref(false)
const total = ref(0)
const dialogVisible = ref(false)
const dialogTitle = ref('')

const queryParams = reactive({
  pageNum: 1,
  pageSize: pagePref.initPageSize('biz:isay', 20),
})

const form = reactive({
  id: undefined,
  content: '',
  status: '0',
})

const rules = {
  content: [{ required: true, message: '内容不能为空', trigger: 'blur' }],
}

const getList = async () => {
  if (initialized.value) loading.value = true
  const res = await httpApis.listIsayApi(queryParams)
  loading.value = false
  initialized.value = true
  if (!res) return
  list.value = res.data.rows
  total.value = res.data.total
}

const resetForm = () => {
  form.id = undefined
  form.content = ''
  form.status = '0'
  formRef.value?.resetFields()
}

const handleAdd = () => {
  resetForm()
  dialogTitle.value = '发布随言'
  dialogVisible.value = true
}

const handleEdit = async (row) => {
  resetForm()
  const res = await httpApis.getIsayApi(row.id)
  if (!res) return
  Object.assign(form, res.data)
  dialogTitle.value = '编辑随言'
  dialogVisible.value = true
}

// closeAfter=true 保存后关弹窗；false 只保存、留在弹窗继续改（新建成功后切成编辑态）
const submitForm = (closeAfter = true) => {
  formRef.value?.validate(async (valid) => {
    if (!valid) return
    const isCreate = !form.id
    const api = form.id ? httpApis.updateIsayApi : httpApis.addIsayApi
    const res = await api({ ...form })
    if (!res) return
    modal.msgSuccess('保存成功')
    if (isCreate && res.data?.id) form.id = res.data.id
    getList()
    if (closeAfter) dialogVisible.value = false
  })
}

const handleDelete = async (row) => {
  const res = await httpApis.deleteIsayApi(row.id)
  if (!res) return
  modal.msgSuccess('删除成功')
  getList()
}

getList()
</script>

<style scoped lang="scss">
.isay-card {
  padding: 20px 24px;
  border-left: 3px solid var(--el-color-primary);
  background: var(--el-bg-color-overlay);
  border-radius: 4px;
  transition: box-shadow 0.2s;
  &:hover {
    box-shadow: 0 2px 12px rgba(0, 0, 0, 0.08);
    .isay-actions { opacity: 1; }
  }
}
.isay-actions { opacity: 0; transition: opacity 0.2s; }
:deep(.markdown-body) {
  font-size: calc(var(--admin-font-reference, 14px) + 1px);
  line-height: 1.8;
  color: var(--el-text-color-primary);
  p { margin: 0 0 8px; }
  p:last-child { margin-bottom: 0; }
  blockquote { margin: 8px 0; padding: 8px 16px; border-left: 4px solid var(--el-color-primary-light-5); color: var(--el-text-color-secondary); background: var(--el-fill-color-lighter); border-radius: 0 4px 4px 0; }
  code { padding: 2px 6px; background: var(--el-fill-color-light); border-radius: 3px; font-size: var(--admin-font-reference, 14px); }
  pre { padding: 12px 16px; background: var(--el-fill-color-light); border-radius: 4px; overflow-x: auto; code { padding: 0; background: none; } }
  img { max-width: 100%; border-radius: 4px; }
  a { color: var(--el-color-primary); }
  ul, ol { padding-left: 20px; margin: 8px 0; }
}
</style>

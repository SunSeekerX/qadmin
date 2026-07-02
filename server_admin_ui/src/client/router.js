import { createWebHistory, createRouter } from 'vue-router'

// 对外业务路由(client 入口): 当前对外业务为空, 仅落地壳 + 兜底
const routes = [
  {
    path: '/redirect/:path(.*)',
    component: () => import('@/client/redirect.vue'),
  },
  { path: '/', component: () => import('@/client/home.vue') },
  { path: '/index', component: () => import('@/client/home.vue') },
  { path: '/isay', component: () => import('@/client/biz/isay/page.vue') },
  { path: '/:pathMatch(.*)*', component: () => import('@/client/404.vue') },
]

const router = createRouter({
  history: createWebHistory(),
  routes,
  scrollBehavior(to, from, savedPosition) {
    return savedPosition || { top: 0 }
  },
})

export default router

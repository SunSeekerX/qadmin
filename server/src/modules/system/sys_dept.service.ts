/*
https://docs.nestjs.com/providers#services
*/

import { Injectable } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { DataSource, FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { SharedService } from 'src/shared/shared.service'
import { ApiException } from 'src/common/types'
import * as tenantHelper from 'src/common/tenant_repository'
import * as tenantContext from 'src/common/tenant_context'
import { SysUser, SysDept } from './system.entities'
import { ReqAddSysDeptDto, ReqSysDeptListDto } from './system.dto'

@Injectable()
export class DeptService {
  constructor(
    @InjectRepository(SysDept) private readonly deptRepository: Repository<SysDept>,
    private readonly sharedService: SharedService,
    private readonly dataSource: DataSource,
  ) {}

  /* 新增或编辑部门 */
  async addOrUpdate(reqAddDeptDto: ReqAddSysDeptDto) {
    let parentMpath = ''
    if (reqAddDeptDto.parentId) {
      const parentDept = await this.findById(reqAddDeptDto.parentId)
      if (!parentDept) throw new ApiException('父部门不存在')
      parentMpath = parentDept.mpath
    }
    ;(reqAddDeptDto as any).parentDeptId = reqAddDeptDto.parentId || null

    const deptId = (reqAddDeptDto as any).deptId
    const isUpdate = !!deptId
    let oldMpath: string | undefined
    if (isUpdate) {
      const exist = await this.findById(deptId)
      if (!exist) throw new ApiException('部门不存在或不属于当前租户')
      ;(reqAddDeptDto as any).tenantId = exist.tenantId
      oldMpath = exist.mpath
      // 禁止挂到自己或自己的子孙下面
      if (reqAddDeptDto.parentId && ('.' + parentMpath).includes('.' + deptId + '.')) {
        throw new ApiException('不能将部门挂载到自身或其子部门下')
      }
    } else {
      // 明文 dto 非实体实例，Subscriber 拦不到，手动设租户号
      ;(reqAddDeptDto as any).tenantId = tenantContext.getRequiredTenantId()
    }
    const __t = new Date()
    ;(reqAddDeptDto as any).deptId ? ((reqAddDeptDto as any).updateTime = __t) : ((reqAddDeptDto as any).createTime = (reqAddDeptDto as any).updateTime = __t)
    await this.dataSource.transaction(async (manager) => {
      const saved = await manager.save(SysDept, reqAddDeptDto as any)
      const newMpath = parentMpath + saved.deptId + '.'
      if (saved.mpath !== newMpath) {
        await manager.update(SysDept, saved.deptId, { mpath: newMpath })
      }
      // 改父级时同步刷新所有子孙的 mpath 精确前缀（禁止 REPLACE 全局子串替换，防 1.21. 被误改为 9.1.29.1.）
      if (isUpdate && oldMpath && oldMpath !== newMpath) {
        await manager.query(
          'UPDATE sys_dept SET mpath = CONCAT(?, SUBSTRING(mpath, CHAR_LENGTH(?) + 1)) WHERE mpath LIKE ? AND dept_id != ?',
          [newMpath, oldMpath, oldMpath + '%', saved.deptId],
        )
      }
    })
  }

  /* 查询部门列表 */
  async list(reqDeptListDto: ReqSysDeptListDto) {
    const where: FindOptionsWhere<SysDept> = { delFlag: '0' }
    if (reqDeptListDto.deptName) {
      where.deptName = Like(`%${reqDeptListDto.deptName}%`)
    }
    if (reqDeptListDto.status) {
      where.status = reqDeptListDto.status
    }
    const qb = this.deptRepository
      .createQueryBuilder('dept')
      .select('dept.deptId', 'deptId')
      .addSelect('dept.createTime', 'createTime')
      .addSelect('dept.deptName', 'deptName')
      .addSelect('dept.orderNum', 'orderNum')
      .addSelect('dept.status', 'status')
      .addSelect('ifnull(dept.parentDeptId,0)', 'parentId')
      .where(where)
    tenantHelper.applyTenant(qb, 'dept')
    return qb
      .orderBy('dept.orderNum', 'ASC')
      .addOrderBy('dept.createTime', 'ASC')
      .getRawMany()
  }

  /* 通过id查询 */
  async findById(deptId: number) {
    return this.deptRepository.findOneBy({ deptId, ...tenantHelper.tenantWhere() })
  }

  /* 通过id查询，返回原始数据 */
  async findRawById(deptId: number | string) {
    const qb = this.deptRepository
      .createQueryBuilder('dept')
      .select('dept.deptId', 'deptId')
      .addSelect('dept.createTime', 'createTime')
      .addSelect('dept.deptName', 'deptName')
      .addSelect('dept.orderNum', 'orderNum')
      .addSelect('dept.status', 'status')
      .addSelect('dept.leader', 'leader')
      .addSelect('dept.phone', 'phone')
      .addSelect('dept.email', 'email')
      .addSelect('ifnull(dept.parentDeptId,0)', 'parentId')
      .where('dept.delFlag = 0')
      .andWhere('dept.deptId = :deptId', { deptId })
    tenantHelper.applyTenant(qb, 'dept')
    return await qb.getRawOne()
  }

  /* 查询除自己(包括子类) 外的所有 */
  async outList(deptId: number | string) {
    const qb = this.deptRepository
      .createQueryBuilder('dept')
      .select('dept.deptId', 'deptId')
      .addSelect('dept.createTime', 'createTime')
      .addSelect('dept.deptName', 'deptName')
      .addSelect('dept.orderNum', 'orderNum')
      .addSelect('dept.status', 'status')
      .addSelect('ifnull(dept.parentDeptId,0)', 'parentId')
      .where('dept.delFlag = 0')
      .andWhere("concat('.',dept.mpath) not like :v", {
        v: '%.' + deptId + '.%',
      })
    tenantHelper.applyTenant(qb, 'dept')
    return await qb.getRawMany()
  }

  /* 通过 parentId 查询其所有孩子 */
  async findChildsByParentId(parentId: string): Promise<SysDept[]> {
    const qb = this.deptRepository
      .createQueryBuilder('dept')
      .where('dept.delFlag = 0')
      .andWhere('dept.parentDeptId = :parentId', { parentId })
    tenantHelper.applyTenant(qb, 'dept')
    return qb.getMany()
  }

  /* 删除部门 */
  async delete(deptId: string, userName: string) {
    const qb = this.deptRepository
      .createQueryBuilder()
      .update()
      .set({ delFlag: '2', updateBy: userName, updateTime: new Date() })
      .where({
        deptId,
      })
    tenantHelper.applyTenantToUpdate(qb)
    return qb.execute()
  }

  /* 查询 部门 树结构 根据数据权限 */
  async treeselectByOrg(dataScopeSql: string) {
    const queryBuilde = this.deptRepository
      .createQueryBuilder('dept')
      .select('dept.deptId', 'id')
      .addSelect('dept.deptName', 'label')
      .addSelect('dept.parentDeptId', 'parentId')
      .innerJoin(SysUser, 'user', 'dept.createBy = user.userName')
      .where('dept.delFlag = 0')
    tenantHelper.applyTenant(queryBuilde, 'dept')
    if (dataScopeSql) {
      queryBuilde.andWhere(dataScopeSql)
    }
    const deptArr = await queryBuilde.getRawMany()
    return this.sharedService.handleTree(deptArr)
  }

  /* 查询 部门 树结构 */
  async treeselect() {
    const qb = this.deptRepository
      .createQueryBuilder('dept')
      .select('dept.deptId', 'id')
      .addSelect('dept.deptName', 'label')
      .addSelect('dept.parentDeptId', 'parentId')
      .where('dept.delFlag = 0')
    tenantHelper.applyTenant(qb, 'dept')
    const deptArr = await qb.getRawMany()
    return this.sharedService.handleTree(deptArr)
  }

  /* 获取角色的数据权限列表 */
  async getCheckedKeys(roleId: number | string): Promise<number[]> {
    const qb = this.deptRepository
      .createQueryBuilder('dept')
      .select('dept.deptId', 'deptId')
      .addSelect('dept.mpath', 'mpath')
      .innerJoin('sys_role_dept', 'rd', 'rd.dept_id = dept.dept_id')
      .innerJoin('sys_role', 'role', 'role.role_id = rd.role_id AND role.del_flag = 0')
      .where('rd.role_id = :roleId', { roleId })
      .andWhere('dept.delFlag = 0')
    tenantHelper.applyTenant(qb, 'dept')
    const deptArr = await qb.getRawMany()
    return deptArr.map((dept) => dept.deptId)
  }

  /* 通过id数组查询 */
  async listByIdArr(deptIdArr: number[]): Promise<SysDept[]> {
    return this.deptRepository.find({
      where: {
        ...tenantHelper.tenantWhere(),
        deptId: In(deptIdArr),
        delFlag: '0',
      },
    })
  }

  /* 通过id数组查询，并只取最后一级 */
  async listByIdArrFilter(deptIdArr: number[]): Promise<SysDept[]> {
    const queryBuilder = this.deptRepository.createQueryBuilder('dept')
    queryBuilder
      .select('dept.deptId', 'deptId')
      .addSelect('dept.mpath')
      .where('dept.delFlag = 0')
      .andWhere({
        deptId: In(deptIdArr),
      })
      .andWhere((qb) => {
        const subQuery = qb
          .subQuery()
          .select('dept2.deptId')
          .from(SysDept, 'dept2')
          .where('dept2.delFlag = 0')
          .andWhere('dept.deptId != dept2.deptId')
          .andWhere({
            deptId: In(deptIdArr),
          })
          .andWhere("concat('.',dept2.mpath) like concat('%.',dept.dept_id,'.%')")
          .getQuery()
        return 'not exists' + subQuery
      })
    tenantHelper.applyTenant(queryBuilder, 'dept')
    const DeptArr = await queryBuilder.getRawMany()
    return DeptArr
  }
}

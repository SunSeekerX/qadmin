package com.qadmin.modules.system.tenant;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.ArrayList;
import java.util.List;
import java.util.function.BiConsumer;
import java.util.function.Function;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.modules.system.tenant.dto.TenantDto;
import com.qadmin.modules.system.tenant.entity.TenantPackage;
import com.qadmin.modules.system.tenant.mapper.TenantPackageMapper;
import org.springframework.stereotype.Service;

// 租户套餐领域服务（对齐 NestJS tenant_package.service.ts）
// 自身不依赖 TenantService：套餐菜单变更后的级联、删除前的在用统计均由调用方以回调注入，保持依赖单向
@Service
public class TenantPackageService {

  private final TenantPackageMapper packageMapper;

  public TenantPackageService(TenantPackageMapper packageMapper) {
    this.packageMapper = packageMapper;
  }

  // 新增套餐（对齐 addPackage，套餐名唯一校验）
  public void addPackage(TenantDto.ReqAddPackage dto) {
    validNameDuplicate(dto.getName(), null);
    TenantPackage pkg = new TenantPackage();
    pkg.setName(dto.getName());
    pkg.setStatus(dto.getStatus());
    pkg.setMenuIds(dto.getMenuIds() == null ? new ArrayList<>() : dto.getMenuIds());
    pkg.setRemark(dto.getRemark());
    packageMapper.insert(pkg);
  }

  // 编辑套餐（对齐 updatePackage），菜单变化时回调 onMenuChange 级联更新该套餐下所有租户角色权限
  public void updatePackage(TenantDto.ReqUpdatePackage dto, BiConsumer<Integer, List<Integer>> onMenuChange) {
    TenantPackage old = findById(dto.getPackageId());
    if (old == null) throw new ApiException("套餐不存在");
    validNameDuplicate(dto.getName(), dto.getPackageId());
    List<Integer> newMenuIds = dto.getMenuIds() == null ? new ArrayList<>() : dto.getMenuIds();
    boolean menuChanged = !sortedEquals(old.getMenuIds(), newMenuIds);
    TenantPackage pkg = new TenantPackage();
    pkg.setPackageId(dto.getPackageId());
    pkg.setName(dto.getName());
    pkg.setStatus(dto.getStatus());
    pkg.setMenuIds(newMenuIds);
    pkg.setRemark(dto.getRemark());
    pkg.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
    packageMapper.updateById(pkg);
    if (menuChanged && onMenuChange != null) onMenuChange.accept(dto.getPackageId(), newMenuIds);
  }

  // 分页查询套餐（对齐 list）
  public PageTable list(TenantDto.ReqPackageList query) {
    QueryWrapper<TenantPackage> qw = new QueryWrapper<>();
    if (query.getName() != null && !query.getName().isEmpty()) qw.like("name", query.getName());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("create_time");
    Page<TenantPackage> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<TenantPackage> result = packageMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 启用套餐列表（新增/编辑租户时下拉用，对齐 listEnabled）
  public List<TenantPackage> listEnabled() {
    QueryWrapper<TenantPackage> qw = new QueryWrapper<>();
    qw.select("package_id", "name").eq("status", "0").orderByAsc("create_time");
    return packageMapper.selectList(qw);
  }

  // 通过 id 查询（对齐 findById）
  public TenantPackage findById(Integer packageId) {
    return packageMapper.selectById(packageId);
  }

  // 校验套餐合法（存在/未停用），返回套餐（对齐 validPackage）
  public TenantPackage validPackage(Integer packageId) {
    TenantPackage pkg = findById(packageId);
    if (pkg == null) throw new ApiException("租户套餐不存在");
    if ("1".equals(pkg.getStatus())) throw new ApiException("套餐【" + pkg.getName() + "】已被停用");
    return pkg;
  }

  // 删除套餐：删除前校验无租户在用（countInUse 回调，防悬空 package_id），对齐 delete
  public void delete(List<Integer> packageIdArr, String userName, Function<Integer, Long> countInUse) {
    if (packageIdArr == null || packageIdArr.isEmpty()) return;
    for (Integer packageId : packageIdArr) {
      long used = countInUse.apply(packageId);
      if (used > 0) {
        TenantPackage pkg = findById(packageId);
        throw new ApiException("套餐【" + (pkg != null ? pkg.getName() : packageId) + "】仍被 " + used + " 个租户使用，无法删除");
      }
    }
    // 软删（del_flag='2'）+ 审计：一条 UPDATE ... WHERE package_id IN(...)，不逐条循环
    com.baomidou.mybatisplus.core.conditions.update.UpdateWrapper<TenantPackage> uw = new com.baomidou.mybatisplus.core.conditions.update.UpdateWrapper<>();
    uw.set("del_flag", "2").set("update_by", userName).set("update_time", LocalDateTime.now(ZoneOffset.UTC)).in("package_id", packageIdArr);
    packageMapper.update(null, uw);
  }

  // 套餐名唯一校验（排除自身）
  private void validNameDuplicate(String name, Integer excludeId) {
    QueryWrapper<TenantPackage> qw = new QueryWrapper<>();
    qw.eq("name", name).last("LIMIT 1");
    TenantPackage exist = packageMapper.selectOne(qw);
    if (exist != null && !exist.getPackageId().equals(excludeId)) throw new ApiException("套餐名已存在，请更换");
  }

  // 两个菜单 id 列表排序后是否相等（判定菜单是否变化）
  private boolean sortedEquals(List<Integer> a, List<Integer> b) {
    List<Integer> la = a == null ? new ArrayList<>() : new ArrayList<>(a);
    List<Integer> lb = b == null ? new ArrayList<>() : new ArrayList<>(b);
    java.util.Collections.sort(la);
    java.util.Collections.sort(lb);
    return la.equals(lb);
  }
}

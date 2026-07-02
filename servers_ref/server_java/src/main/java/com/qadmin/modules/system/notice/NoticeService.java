package com.qadmin.modules.system.notice;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.List;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.modules.system.notice.dto.NoticeDto;
import com.qadmin.modules.system.notice.entity.Notice;
import com.qadmin.modules.system.notice.mapper.NoticeMapper;
import org.springframework.stereotype.Service;

// 通知公告领域服务（对齐 NestJS notice.service.ts）。租户隔离由 TenantLine 插件横切，本层不管 tenant_id
@Service
public class NoticeService {

  private final NoticeMapper noticeMapper;

  public NoticeService(NoticeMapper noticeMapper) {
    this.noticeMapper = noticeMapper;
  }

  // 新增或编辑公告（对齐 addOrUpdate，编辑时校验存在且属于当前租户）
  public void addOrUpdate(NoticeDto.ReqSaveNotice dto, String userName) {
    Notice notice = new Notice();
    notice.setNoticeTitle(dto.getNoticeTitle());
    notice.setNoticeType(dto.getNoticeType());
    notice.setNoticeContent(dto.getNoticeContent());
    notice.setStatus(dto.getStatus());
    notice.setRemark(dto.getRemark());
    if (dto.getNoticeId() != null) {
      Notice exist = noticeMapper.selectById(dto.getNoticeId());
      if (exist == null) throw new ApiException("公告不存在或不属于当前租户");
      notice.setNoticeId(dto.getNoticeId());
      notice.setUpdateBy(userName);
      notice.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
      noticeMapper.updateById(notice);
    } else {
      notice.setCreateBy(userName);
      notice.setUpdateBy(userName);
      noticeMapper.insert(notice);
    }
  }

  // 分页查询公告（对齐 list，列表不返回 notice_content）
  public PageTable list(NoticeDto.ReqNoticeList query) {
    QueryWrapper<Notice> qw = new QueryWrapper<>();
    qw.select("notice_id", "notice_title", "create_by", "create_time", "notice_type", "status");
    if (query.getNoticeTitle() != null && !query.getNoticeTitle().isEmpty()) qw.like("notice_title", query.getNoticeTitle());
    if (query.getCreateBy() != null && !query.getCreateBy().isEmpty()) qw.like("create_by", query.getCreateBy());
    if (query.getNoticeType() != null && !query.getNoticeType().isEmpty()) qw.eq("notice_type", query.getNoticeType());
    Page<Notice> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<Notice> result = noticeMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 通过 id 查公告（对齐 findById，租户插件自动过滤）
  public Notice findById(Integer noticeId) {
    return noticeMapper.selectById(noticeId);
  }

  // 删除公告（物理删，批量，对齐 delete；租户插件自动加 tenant_id 防跨租户删）
  public void delete(List<Integer> noticeIdArr) {
    if (noticeIdArr == null || noticeIdArr.isEmpty()) return;
    noticeMapper.deleteByIds(noticeIdArr);
  }
}

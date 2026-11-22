package com.qadmin.modules.monitor.frontend;
import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.modules.monitor.frontend.mapper.*;
import java.time.*;
import java.util.*;
import org.springframework.stereotype.Service;

@Service
public class FrontendStore implements FrontendEngine.Store {
  private final FrontendConfigMapper configs; private final FrontendAlertMapper alerts;private final ObjectMapper mapper;
  public FrontendStore(FrontendConfigMapper configs,FrontendAlertMapper alerts,ObjectMapper mapper){this.configs=configs;this.alerts=alerts;this.mapper=mapper;}
  public String config(){var r=configs.selectById(1);return r==null?null:r.getConfig();}
  public void saveConfig(String json){var r=configs.selectById(1);boolean fresh=r==null;if(fresh){r=new FrontendConfigEntity();r.setId(1);}r.setConfig(json);if(fresh)configs.insert(r);else configs.updateById(r);}
  public boolean hasAlert(String id){return alerts.selectById(id)!=null;}
  public void saveAlert(String id,String state,String payload){var r=new FrontendAlertEntity();r.setId(id);r.setState(state);r.setPayload(payload);r.setUpdatedAt(LocalDateTime.now(ZoneOffset.UTC));if(alerts.selectById(id)==null)alerts.insert(r);else alerts.updateById(r);}
  @SuppressWarnings("unchecked") public Map<String,Object> alerts(Map<String,String> q){var filter=new QueryWrapper<FrontendAlertEntity>();for(String key:List.of("project","app","environment")){String v=q.get(key);if(v!=null&&!v.isEmpty())filter.apply("JSON_UNQUOTE(JSON_EXTRACT(`payload`, '$."+key+"')) = {0}",v);}if(q.get("state")!=null&&!q.get("state").isEmpty())filter.eq("state",q.get("state"));filter.orderByDesc("updated_at").orderByAsc("id");var page=alerts.selectPage(new Page<FrontendAlertEntity>(Long.parseLong(q.get("page")),Long.parseLong(q.get("limit"))),filter);List<Map<String,Object>> rows=new ArrayList<>();for(var r:page.getRecords()){try{Map<String,Object> row=mapper.readValue(r.getPayload(),LinkedHashMap.class);row.put("id",r.getId());row.put("updatedAt",r.getUpdatedAt().toInstant(ZoneOffset.UTC).toString());rows.add(row);}catch(Exception e){throw new IllegalStateException("Stored frontend alert JSON invalid",e);}}return FrontendEngine.map("rows",rows,"total",page.getTotal());}
  public void cleanupAlerts(){LocalDateTime before=LocalDateTime.now(ZoneOffset.UTC).minusDays(30);var old=alerts.selectList(new QueryWrapper<FrontendAlertEntity>().select("id").eq("state","healthy").lt("updated_at",before).orderByAsc("updated_at","id").last("LIMIT 1000"));if(!old.isEmpty())alerts.delete(new QueryWrapper<FrontendAlertEntity>().in("id",old.stream().map(FrontendAlertEntity::getId).toList()).eq("state","healthy").lt("updated_at",before));}
}

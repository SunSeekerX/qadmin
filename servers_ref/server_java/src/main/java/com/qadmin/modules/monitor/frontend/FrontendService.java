package com.qadmin.modules.monitor.frontend;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.shared.*;
import java.util.*;
import org.springframework.data.redis.core.StringRedisTemplate;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;

@Service
public class FrontendService {
  public final FrontendEngine engine;
  private final com.qadmin.config.AppProperties props;
  public FrontendService(ObjectMapper mapper,ClickHouseService ch,FrontendStore store,StringRedisTemplate redis,com.qadmin.config.AppProperties props){this.props=props;engine=new FrontendEngine(mapper,new FrontendEngine.Ch(){
    public List<Map<String,Object>> query(String sql,Map<String,Object> p){return ch.query(sql,p);}
    public void insert(String table,List<Map<String,Object>> rows){ch.frontendInsert(table,rows);}
    public void command(String sql,Map<String,Object> p){ch.frontendCommand(sql,p);}
  },store,redis,SysRedisKeys.FRONTEND);}
  @Scheduled(fixedDelay=10000,initialDelay=10000) public void maintain(){if(!props.isDisableCron())engine.maintain();}
}

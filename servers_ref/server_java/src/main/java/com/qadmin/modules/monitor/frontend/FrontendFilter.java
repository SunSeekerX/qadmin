package com.qadmin.modules.monitor.frontend;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.config.AppProperties;
import jakarta.servlet.*;
import jakarta.servlet.http.*;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import org.springframework.core.Ordered;
import org.springframework.core.annotation.Order;
import org.springframework.stereotype.Component;
import org.springframework.web.filter.OncePerRequestFilter;

/** Public telemetry owns narrow CORS/body/rate boundaries before global authentication. */
@Component @Order(Ordered.HIGHEST_PRECEDENCE+5)
public class FrontendFilter extends OncePerRequestFilter {
  private final FrontendEngine engine;private final String path;private final ObjectMapper mapper;
  public FrontendFilter(FrontendService service,AppProperties props,ObjectMapper mapper){engine=service.engine;path=props.getApiPrefix()+"/monitor/frontend/events";this.mapper=mapper;}
  @Override protected void doFilterInternal(HttpServletRequest req,HttpServletResponse res,FilterChain chain)throws ServletException,IOException{
    if(!req.getRequestURI().equals(path)||!(req.getMethod().equals("POST")||req.getMethod().equals("OPTIONS"))){chain.doFilter(req,res);return;}
    try{String origin=req.getHeader("Origin"),own=FrontendEngine.requestOrigin(req);if(!engine.allowed(engine.config(false),null,origin,own))throw new FrontendEngine.Failure(403,"来源未开启采集");res.setHeader("Access-Control-Allow-Origin",origin);res.setHeader("Vary","Origin");res.setHeader("Access-Control-Allow-Methods","POST, OPTIONS");res.setHeader("Access-Control-Allow-Headers","Content-Type");res.setHeader("Access-Control-Max-Age","600");if(req.getMethod().equals("OPTIONS")){res.setStatus(204);return;}if(!engine.rate(FrontendEngine.clientIp(req)))throw new FrontendEngine.Failure(429,"采集频率超限");if(req.getContentType()==null||!req.getContentType().split(";",2)[0].trim().equalsIgnoreCase("application/json"))throw new FrontendEngine.Failure(415,"仅支持JSON");byte[] bytes=req.getInputStream().readNBytes(65537);if(bytes.length>65536)throw new FrontendEngine.Failure(413,"上报超过64KiB");Object data=engine.ingest(engine.parse(new String(bytes,StandardCharsets.UTF_8)),origin,own);res.setContentType("application/json;charset=UTF-8");mapper.writeValue(res.getWriter(),FrontendEngine.map("code",200,"msg","Ok","data",data));}
    catch(FrontendEngine.Failure e){res.setStatus(e.status);res.setContentType("application/json;charset=UTF-8");mapper.writeValue(res.getWriter(),FrontendEngine.map("code",e.status,"msg",e.getMessage()));}
    catch(Exception e){logger.error("Frontend telemetry ingestion failed",e);res.setStatus(503);res.setContentType("application/json;charset=UTF-8");mapper.writeValue(res.getWriter(),FrontendEngine.map("code",503,"msg","性能采集暂不可用"));}
  }
}

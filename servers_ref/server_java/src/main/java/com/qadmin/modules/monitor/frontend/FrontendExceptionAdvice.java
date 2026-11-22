package com.qadmin.modules.monitor.frontend;
import org.springframework.core.annotation.Order;
import org.springframework.http.ResponseEntity;
import org.springframework.web.bind.annotation.*;
@RestControllerAdvice @Order(-100) @com.qadmin.common.Keep
public class FrontendExceptionAdvice {
  @ExceptionHandler(FrontendEngine.Failure.class) public ResponseEntity<?> invalid(FrontendEngine.Failure e){return ResponseEntity.status(e.status).body(FrontendEngine.map("code",e.status,"msg",e.getMessage()));}
}

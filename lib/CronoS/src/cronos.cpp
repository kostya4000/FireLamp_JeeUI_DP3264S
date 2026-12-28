/*                                                                                                                                                            
PZEM EDL - PZEM Event Driven Library                                                                                                                          
                                                                                                                                                              
This code implements communication and data exchange with PZEM004T V3.0 module using MODBUS proto                                                             
and provides an API for energy metrics monitoring and data processing.                                                                                        
                                                                                                                                                              
This file is part of the 'PZEM event-driven library' project.                                                                                                 
                                                                                                                                                              
Copyright (C) Emil Muratov, 2021                                                                                                                              
GitHub: https://github.com/vortigont/pzem-edl                                                                                                                 
*/
#include "cronos.hpp"
#include <ctime>
#ifdef CRONOS_DEBUG
#include "esp_log.h"
#endif

#define DEFAULT_RESCHEDULING_TIME   1000  // millseconds
#define CRONOS_TASK_MAX_LATE_TIME   3     // seconds, when evaluating tasks, consider this value as max late threshold for task to run
#define CRONOS_TMR_NOWAIT           0     // never block on the shared timers command queue
                                          // if current time differentce with tasks next_run time is larger than that, skip task's run as too late
                                          // this value is threshold for situations like time skew adjustment or too long scheduler run for some reason

static constexpr const char* tag = "CronoS";

CronoS_Task::CronoS_Task(const char* expression){
  setExpr(expression);
}

void CronoS_Task::setExpr(const char* expr){
  const char* err;
  cron_parse_expr(expr, &rule, &err);
  valid = (err == NULL);
/*
  if (!valid){
    ESP_LOGW(tag, "Task expr invalid: %s\n", err);
  }
*/
}


cronos_tid CronoS::addCallback(const char* expression, CronoS_Callback_t cb, void* arg){
  cronos_tid id;
  bool kick = false;
  {
    std::lock_guard<std::mutex> lock(_mtx);
    _tasks.emplace_back(std::make_unique<CronoS_Callback>(expression, cb, arg));
    id = ++_cnt;
    _tasks.back()->_id = id;

    if (_tasks.back()->valid){
      std::time_t now;
      std::time(&now);
      _tasks.back()->next_run = cron_next(&_tasks.back()->rule, now);
#ifdef CRONOS_DEBUG
      ESP_LOGD(tag, "Task: %u, time: %u, next run:%llu (%u sec)\n", id, now, _tasks.back()->next_run, _tasks.back()->next_run - now );
#endif
      kick = (_tmr && xTimerIsTimerActive(_tmr));
    } else {
#ifdef CRONOS_DEBUG
      ESP_LOGW(tag, "task's cron expression is invalid!" );
#endif
    }
  }
  if (kick)
    xTimerChangePeriod(_tmr, 1, CRONOS_TMR_NOWAIT);
  return id;
}


CronoS::~CronoS(){
  if (_tmr){
    xTimerStop( _tmr, CRONOS_TMR_NOWAIT );
    xTimerDelete( _tmr, CRONOS_TMR_NOWAIT );
    _tmr = nullptr;
  }
}


void CronoS::start(){
  if (!_tmr){
    _tmr = xTimerCreate(tag,
                    1,        // we start with a 1 tick timer, it will recalculate on next run
                    pdTRUE,
                    static_cast<void*>(this),
                    [](TimerHandle_t h) { static_cast<CronoS*>(pvTimerGetTimerID(h))->_evaluate(); }
                  );
  }
  // ChangePeriod both starts a dormant timer and re-arms an active one.
  if (_tmr)
    xTimerChangePeriod(_tmr, 1, CRONOS_TMR_NOWAIT);
}

void CronoS::stop(){
  if (_tmr)
    xTimerStop(_tmr, CRONOS_TMR_NOWAIT);
}

void CronoS::clear(){
  {
    std::lock_guard<std::mutex> lock(_mtx);
    _tasks.clear();
  }
  stop();
};

void CronoS::_evaluate(){
#ifdef CRONOS_DEBUG
  ESP_LOGV(tag, "CronoS: eval tasks\n");
#endif
  std::time_t now;    // by default reevaluate tasks at least once in a minute
  std::time(&now);
  bool empty = false;

  {
    std::lock_guard<std::mutex> lock(_mtx);
    if (_tasks.empty()){
      empty = true;
    } else {
      for (auto i = _tasks.begin(); i != _tasks.end(); ++i){
        // skip malformed/disabled tasks
        if (!(*i)->valid){
#ifdef CRONOS_DEBUG
          ESP_LOGW(tag, "skip malformed task id:%u\n", (*i)->getID());
#endif
          continue;
        }

        // execute on-time tasks and tasks that are late for no more then CRONOS_TASK_MAX_LATE_TIME sec
        if (now == (*i)->next_run || (now > (*i)->next_run && ( now - (*i)->next_run <= CRONOS_TASK_MAX_LATE_TIME) ) ){
#ifdef CRONOS_DEBUG
          ESP_LOGI(tag, "exec task:%u\n", (*i)->getID());
#endif
          (*i)->cronos_run();
          (*i)->next_run = cron_next(&(*i)->rule, now);
          // give other tasks a chance to run before the next due task
          if (_tmr)
            xTimerChangePeriod(_tmr, 1, CRONOS_TMR_NOWAIT);
          return;
        } else {
          // recalculate next time to handle large time adjustments
          (*i)->next_run = cron_next(&((*i)->rule), now);
#ifdef CRONOS_DEBUG
          ESP_LOGV(tag,"task id:%u next run in %llu sec\n", (*i)->getID(), (*i)->next_run - now);
#endif
        }
      }
      if (_tmr)
        xTimerChangePeriod(_tmr, pdMS_TO_TICKS(DEFAULT_RESCHEDULING_TIME), CRONOS_TMR_NOWAIT);
    }
  }

  if (empty)
    stop();
}

void CronoS::removeTask(cronos_tid id){
  std::lock_guard<std::mutex> lock(_mtx);
  for (auto i = _tasks.begin(); i != _tasks.end(); ++i){
    if (i->get()->_id == id){
      _tasks.erase(i);
      return;
    }
  }
}

int CronoS::getCrontab(cronos_tid id, char *buffer, int buffer_len, int expr_len, const char **error) const {
  //std::lock_guard<std::mutex> lock(_mtx);
  for (auto i = _tasks.begin(); i != _tasks.end(); ++i){
    if (i->get()->_id == id){
      return cron_generate_expr(&((*i)->rule), buffer, buffer_len, expr_len, error);
    }
  }

  return -1;
}

void CronoS::setExpr(cronos_tid id, const char *expr){
  std::lock_guard<std::mutex> lock(_mtx);
  for (auto &t : _tasks ){
    if (t->getID() == id){
      t->setExpr(expr);
      if (t->valid){
        std::time_t now;
        std::time(&now);
        t->next_run = cron_next(&(t->rule), now);
      }
      return;
    }
  }
}

void CronoS::reload(){
  {
    std::lock_guard<std::mutex> lock(_mtx);
    std::time_t now;
    std::time(&now);
    for (auto i = _tasks.begin(); i != _tasks.end(); ++i){
      if ( (*i)->valid )
        (*i)->next_run = cron_next(&(*i)->rule, now);
    }
  }
  start();
}
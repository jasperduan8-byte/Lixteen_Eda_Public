#pragma once

#include <string>
#include <vector>

#include <lixteen/workbench/messages_model.h>

class BOARD;
class PROJECT;

int LixteenSyncSchematicDiffPairsToBoard( BOARD*                    aBoard,
                                          PROJECT&                  aPrj,
                                          std::vector<std::string>* aOutLogs = nullptr );

int LixteenApplyProjectAutoImpedanceRules( BOARD*                    aBoard,
                                            PROJECT&                  aPrj,
                                            bool                      aForceEvenIfDisabled = false,
                                            std::vector<std::string>* aOutLogs             = nullptr );

std::vector<lixteen::workbench::DiagnosticEntry> LixteenEvaluateBoardImpedanceDrc( BOARD*   aBoard,
                                                                                  PROJECT& aPrj, std::string* aSkipped = nullptr );
